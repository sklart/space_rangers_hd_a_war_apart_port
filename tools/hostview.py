#!/usr/bin/env python3
"""Play or test the native Space Rangers host port."""
import argparse
import importlib.util
import json
import os
from pathlib import Path
import re
import secrets
import signal
import shutil
import subprocess
import sys
import sysconfig
import time

from hostview import scenario
from hostview import battle as battle_session
from hostview import windows as windows_session
from hostview.capture import ppm_to_png
from hostview.input import publish
from hostview.provenance import digest
from hostview.reporting import report
from hostview.replay import DIAGNOSTIC_LABEL, MAX_RECORDING_MS, recording
from hostview.session import HOST_BUILD, ROOT, Unavailable, campaign, checked_build, new_run, run_scenario
from hostview.visual import compare


CAMPAIGN_ROUTES = {
    "new-game": ("--campaign",), "settings": (), "inventory": ("--ship-inventory",),
    "trade": ("--trade-roundtrip",), "quest": (),
    "arcade": ("--arcade-pad", "--arcade-weapons", "--normal-exit"),
    "save": ("--campaign", "--save"), "resave": (), "load": (),
    "map": ("--system-targets",), "galaxy": ("--galaxy-pad",),
    "journal": ("--journal-entry", "Журнал HostView"), "menu": ("--quit-main-menu",),
}


def local_tk():
    if sys.platform != "linux" or importlib.util.find_spec("tkinter") is not None:
        return
    if os.environ.get("SRHD_HOSTVIEW_LOCAL_TK"):
        return
    root = ROOT / "build/hostview/wsl-deps/root/usr"
    python_lib = root / "lib" / f"python{sys.version_info.major}.{sys.version_info.minor}"
    if not (python_lib / "tkinter").is_dir():
        return
    env = dict(os.environ, SRHD_HOSTVIEW_LOCAL_TK="1", TCL_LIBRARY=str(root / "share/tcltk/tcl8.6"),
               TK_LIBRARY=str(root / "share/tcltk/tk8.6"))
    native_lib = root / "lib" / sysconfig.get_config_var("MULTIARCH")
    for key, paths in (("PYTHONPATH", [python_lib, python_lib / "lib-dynload"]),
                       ("LD_LIBRARY_PATH", [native_lib])):
        entries = [str(path) for path in paths]
        if env.get(key):
            entries.append(env[key])
        env[key] = os.pathsep.join(entries)
    os.execvpe(sys.executable, [sys.executable, *sys.argv], env)


def fixture_seed(value):
    if type(value) not in (int, str):
        raise argparse.ArgumentTypeError("fixture seed must be an integer")
    seed = int(value)
    if not 1 <= seed <= 2_147_483_647:
        raise argparse.ArgumentTypeError("fixture seed must be between 1 and 2147483647")
    return seed


def build(args):
    if sys.platform != "linux" or not shutil.which("systemd-run"):
        raise Unavailable("use Linux/WSL with systemd-run for the constrained host build")
    command = ["systemd-run", "--user", "--wait", "--pipe", f"--working-directory={ROOT}",
               "-p", "CPUQuota=125%", "-p", "MemoryHigh=2G", "-p", "Nice=10",
               sys.executable, str(ROOT / "tools/build.py"), "--target", "host", "--profile", "release",
               "--jobs", str(args.jobs), "--build-dir", str(args.host_build.resolve())]
    return subprocess.call(command)


def keyboard_recording_marker(host, args):
    raw = host.stage / "input-recording.txt"
    gate = host.stage / "record-input"
    if args.command != "record" or getattr(args, "after_load", False):
        try:
            generation = int(gate.read_text(encoding="ascii"))
        except FileNotFoundError:
            return None
        raw = raw.with_name(f"{raw.name}.{generation}")
    try:
        offset = raw.stat().st_size
    except FileNotFoundError:
        offset = 0
    return {"at": time.monotonic_ns() // 1_000_000, "raw_offset": offset}


def interactive(args, output):
    result = {"status": "RUNNING", "steps": [], "frames": []}
    report(output, result)
    after_load = getattr(args, "after_load", False)
    if args.command == "record":
        args.observe_checkpoints = True
    if after_load:
        print("Recording waits for the selected save to be loaded from the game menu.", flush=True)
    initial_checkpoint = None
    with campaign(args, output, interactive=True) as host:
        panel = None
        restore_possible = after_load
        if args.panel:
            try:
                from hostview.panel import Panel
                panel = Panel(host, result, args)
            except ImportError as error:
                raise Unavailable("the developer panel requires python3-tk") from error
        while host.process.poll() is None:
            host.inspect()
            if (restore_possible and initial_checkpoint is None and
                    host.screen in (scenario.SCREENS["NewGame"], scenario.SCREENS["Settings"])):
                restore_possible = False
                print("Recording checkpoint preparation was interrupted by a different game route.", flush=True)
            if (restore_possible and initial_checkpoint is None and host.observed_events["LoadCompleted"] and
                    host.screen in (scenario.SCREENS["Hangar"], scenario.SCREENS["Planet"],
                                    scenario.SCREENS["StarSystem"], scenario.SCREENS["Trade"],
                                    scenario.SCREENS["Government"])):
                initial_checkpoint = {"screen": host.screen, "state": host.checkpoint.copy()}
                publish(host.stage / "record-input", "1\n")
                print("Recording started from the loaded checkpoint.", flush=True)
            if panel:
                panel.update()
            request = host.osk()
            if request is None:
                time.sleep(0.05)
                continue
            try:
                import tkinter as tk
                from tkinter import messagebox, simpledialog
            except ImportError as error:
                host.respond_to_osk(request, None)
                raise Unavailable("interactive text entry requires python3-tk") from error
            _, minimum, maximum, header, initial = request
            root = tk.Tk()
            root.withdraw()
            try:
                while True:
                    value = simpledialog.askstring("Rangers HostView", header, initialvalue=initial, parent=root)
                    marker = keyboard_recording_marker(host, args)
                    try:
                        host.respond_to_osk(request, value)
                    except ValueError:
                        messagebox.showerror("Rangers HostView", f"{minimum}–{maximum}", parent=root)
                        continue
                    if marker is not None:
                        with (output / "logs/osk-recording.jsonl").open("a", encoding="utf-8") as stream:
                            stream.write(json.dumps(dict(marker, value=value), ensure_ascii=False) + "\n")
                    break
            finally:
                root.destroy()
        status = host.process.returncode
        host.inspect()
        stopped_at = time.monotonic_ns() // 1_000_000
        if panel and not panel.closed:
            panel.hide()
        if status != 0:
            raise RuntimeError(f"SDL campaign exited with code {status}")
    result.update(status="PASS", exit=status, presentation=host.presentation)
    if (args.fps is not None and
            (host.presentation.get("applied_limit") != args.fps or not host.presentation.get("presented_frames"))):
        raise RuntimeError("presentation FPS limit was not confirmed by the renderer")
    if args.command == "record":
        if after_load and initial_checkpoint is None:
            raise Unavailable("the selected checkpoint was not loaded before the session exited")
        content = recording(output / "logs/input-recording.txt", output / "logs/osk-recording.jsonl",
                            end_at_ms=stopped_at, observations=host.recorded_observations)
        initial = initial_checkpoint["screen"] if initial_checkpoint else host.initial_screen
        content.update(build=host.manifest, initial_screen=initial, initial_checkpoint=initial_checkpoint,
                       observations_truncated=host.observations_truncated,
                       final_observed_state={"screen": host.screen, "checkpoint": host.checkpoint,
                                             "government_battle": host.government_battle},
                       recording_type="checkpoint" if initial_checkpoint else "startup" if initial else "diagnostic")
        if content["recording_type"] == "diagnostic":
            content["recording_warning"] = DIAGNOSTIC_LABEL
        publish(output / "recording.json", json.dumps(content, ensure_ascii=False, indent=2) + "\n")
        result.update(recording_type=content["recording_type"], recording_truncated=content["truncated"])
    return result


def matrixgame(args, output):
    if sys.platform != "win32":
        raise Unavailable("MatrixGame D3D9 uses Windows Python")
    child = output / "matrixgame"
    command = [sys.executable, str(ROOT / "tools/matrixgame_reference_two_battles_runtime.py"),
               "--binary", str(args.binary.resolve()), "--game-root", str(args.game_root.resolve()),
               "--fixture", str(args.fixture.resolve()), "--output", str(child),
               "--require-pad-checks", "--require-resource-checks"]
    env = dict(os.environ)
    env.pop("SRHD_HOSTVIEW_BATTLE_FRAMES", None)
    if args.capture:
        env["SRHD_HOSTVIEW_BATTLE_FRAMES"] = "1"
    with (output / "logs/stdout.log").open("wb") as out, (output / "logs/stderr.log").open("wb") as err:
        completed = subprocess.run(command, cwd=ROOT, stdout=out, stderr=err, timeout=620, env=env)
    evidence_path = child / "result.json"
    if not evidence_path.is_file():
        raise RuntimeError("MatrixGame did not produce native evidence")
    evidence = json.loads(evidence_path.read_text(encoding="utf-8"))
    passed = completed.returncode == 0 and evidence.get("status", "").split(";")[0] == "PASS"
    frames = []
    for index, frame in enumerate((child / "output").rglob("*.png"), 1):
        name = f"battle-{index}"
        shutil.copyfile(frame, output / "frames" / f"{name}.png")
        frames.append(name)
    if args.capture and not frames:
        raise RuntimeError("MatrixGame binary produced no requested frames; use a reference driver built with capture support")
    return {"status": "PASS" if passed else "FAIL", "backend": "windows-d3d9",
            "fixture": True, "scope": "Native reference driver can position the pointer and prepare battle state",
            "native_evidence": evidence, "frames": frames}


def run_route_process(command, output):
    with (output / "logs/stdout.log").open("wb") as out, (output / "logs/stderr.log").open("wb") as err:
        process = subprocess.Popen(command, cwd=ROOT, stdout=out, stderr=err, start_new_session=True)
        try:
            return process.wait(timeout=900)
        except (subprocess.TimeoutExpired, KeyboardInterrupt):
            os.killpg(process.pid, signal.SIGTERM)
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                os.killpg(process.pid, signal.SIGKILL)
                process.wait(timeout=5)
            raise


def campaign_route(args, output):
    binary, host_report, binary_hash, revision, _ = checked_build(args)
    if not (args.game_root / "CFG/Main.dat").is_file():
        raise Unavailable("campaign routes require original game resources")
    publish(output / "manifest.json", json.dumps({
        "session": output.name, "command": "route", "route": args.route,
        "binary_sha256": binary_hash, "build_id": host_report.get("build_id"), "checkout_revision": revision,
        "fixture_seed": args.seed,
    }, indent=2) + "\n")
    if args.route == "arcade-tempo":
        child = output / "arcade-tempo"
        target = ROOT / "tools/arcade_runtime_probe.py"
        command = [sys.executable, str(target), "--tempo", "--build", "--variant", "product",
                   "--host-build", str(binary.parent), "--output", str(child),
                   "--game-root", str(args.game_root.resolve()),
                   "--config-root", str((args.config_root or args.game_root).resolve())]
        status = run_route_process(command, output)
        evidence_path = child / "tempo-result.json"
        if not evidence_path.is_file():
            raise RuntimeError(f"arcade tempo probe exited {status} without a native result")
        evidence = json.loads(evidence_path.read_text(encoding="utf-8"))
        passed = status == 0 and evidence.get("status") == "PASS"
        return {"status": "PASS" if passed else "FAIL", "route": args.route,
                "native_evidence": evidence}
    if args.route in {"inventory", "trade", "resave", "load", "map", "galaxy", "journal"} and not args.save:
        raise Unavailable(f"{args.route} needs --save with an isolated campaign fixture")
    if args.route == "quest" and not args.answer:
        raise Unavailable("quest needs a known original route supplied through --answer")
    child = output / "campaign"
    command = [sys.executable, str(ROOT / "tools/campaign_controller_route.py"),
               "--local-runtime", "--game-root", str(args.game_root.resolve()),
               "--config-root", str((args.config_root or args.game_root).resolve()),
               "--host-build", str(binary.parent), "--route-output", str(child),
               *CAMPAIGN_ROUTES[args.route]]
    if args.capture:
        command.append("--hostview-captures")
    if args.seed is not None:
        command.extend(("--fixture-seed", str(args.seed)))
    if args.save:
        command.extend(("--load-save", str(args.save.resolve())))
    if args.route == "resave":
        command.extend(("--resave-name", args.save_name))
    if args.route == "load" and args.expect_checkpoint:
        command.extend(("--expect-checkpoint", str(args.expect_checkpoint.resolve())))
    if args.route == "quest":
        command.extend(("--quest-answers", *args.answer, "--quest-outcome", args.quest_outcome))
        if args.quest_group is not None:
            command.extend(("--quest-group", str(args.quest_group)))
        if args.quest_entry is not None:
            command.extend(("--quest-list-entry", str(args.quest_entry)))
    status = run_route_process(command, output)
    evidence_path = child / "result.json"
    if not evidence_path.is_file():
        raise RuntimeError(f"campaign route exited {status} without a native result")
    evidence = json.loads(evidence_path.read_text(encoding="utf-8"))
    passed = status == 0 and evidence.get("status") == "PASS"
    frames = []
    stage = Path(evidence.get("stage", child)).resolve()
    if stage.is_relative_to(child):
        for frame in evidence.get("scene_frames", []):
            number = frame["sequence"]
            original = stage / "frames" / f"frame-{number}.ppm"
            if frame.get("complete") and original.is_file():
                label = frame.get("label", "")
                name = label if re.fullmatch(r"[a-zA-Z0-9_-]+", label) and label not in frames else f"campaign-{number}"
                destination = output / "frames" / f"{name}.png"
                ppm_to_png(original, destination, (frame["width"], frame["height"]))
                publish(destination.with_suffix(".json"), json.dumps(frame) + "\n")
                frames.append(name)
    saved = evidence.get("manual_save_path")
    return {"status": "PASS" if passed else "FAIL", "route": args.route,
            "fixture": bool(args.save), "save_for_next_run": saved, "native_evidence": evidence,
            "error": evidence.get("error", ""), "frames": frames}


def campaign_quicksave(args, output):
    """Prove load, original QuickSave, and reload in two separate native processes."""
    source = args.save.resolve(strict=True)
    if source.suffix.casefold() != ".sav":
        raise ValueError("--save requires a .sav file")
    args.observe_checkpoints = True
    before = digest(source)
    primary = "QuickSave.sav"
    initial = output / "fixture" / primary
    initial.parent.mkdir()
    original_config = (args.config_root or args.game_root).resolve() / "CFG.TXT"
    settings = original_config.read_bytes() if original_config.is_file() else b""
    unicode_settings = settings.startswith((b"\xff\xfe", b"\xfe\xff"))
    if unicode_settings:
        byte_order = "utf-16-le" if settings.startswith(b"\xff\xfe") else "utf-16-be"
        encoded = settings[2:].decode(byte_order).encode("utf-8")
    else:
        encoded = settings
    encoded = re.sub(rb"(?im)^[ \t]*QuickSaveExtraSlots[ \t]*=[^\r\n]*", b"", encoded)
    encoded += b"\r\nQuickSaveExtraSlots=2\r\n"
    args.quicksave_config = initial.parent / "CFG.TXT"
    args.quicksave_config.write_bytes(settings[:2] + encoded.decode("utf-8").encode(byte_order)
                                      if unicode_settings else encoded)
    shutil.copyfile(source, initial)
    if digest(initial) != before:
        raise ValueError("quicksave fixture copy does not match the input")
    args.save = initial
    with campaign(args, output) as first:
        original = first.restore_checkpoint()
        first.mark_events()
        first.pad.buttons = {"ZL", "ZR", "MINUS"}
        first.pad.submit(timeout=30)
        first.pad.buttons.clear()
        first.pad.submit(timeout=30)
        started = first.wait(lambda: first.event("SaveStarted", slot=primary), "quicksave started")
        saved = first.wait(lambda: first.event("SaveCompleted", slot=primary), "quicksave committed", 90_000)
        previous = saved["rotation"]["previous_slots"]
        if (saved["operation"] != started["operation"] or len(previous) != 3 or
                previous[0]["backup"]["sha256"] != before or
                previous[0]["archived"]["sha256"] != before or
                any(item["backup"] is not None or item["archived"] is not None for item in previous[1:])):
            raise ValueError("quicksave evidence does not match the observed start, rotation and original fixture")
    args.save = output / "user/config/save" / primary
    if digest(args.save) != saved["sha256"] or (args.save.parent / "save.tmp").exists():
        raise ValueError("published quicksave changed or its temporary file was retained after shutdown")
    reload = output / "reload"
    (reload / "logs").mkdir(parents=True)
    (reload / "frames").mkdir()
    with campaign(args, reload) as second:
        restored = second.restore_checkpoint(original)
    if (digest(source) != before or
            ((original_config.read_bytes() if original_config.is_file() else b"") != settings)):
        raise ValueError("original save fixture or settings changed on disk")
    return {"status": "PASS", "fixture_sha256": before, "quicksave": saved,
            "before": original, "after_reload": restored,
            "save_transactions": first.save_trace, "original_inputs_unchanged": True}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    compile_host = commands.add_parser("build")
    compile_host.add_argument("--jobs", type=int, choices=(1, 2), default=2)
    compile_host.add_argument("--backend", choices=("linux", "windows"), default="linux")
    compile_host.add_argument("--host-build", type=Path)
    compile_host.add_argument("--deps-root", type=Path, default=battle_session.WINDOWS_DEPS)
    compile_battle = commands.add_parser("battle-build")
    compile_battle.add_argument("--jobs", type=int, choices=(1, 2), default=2)
    compile_battle.add_argument("--host-build", type=Path, default=HOST_BUILD)
    compile_battle.add_argument("--deps-root", type=Path, default=battle_session.WINDOWS_DEPS,
                                help="root of the prepared Windows x64 dependencies")
    for mode in ("battle-play", "battle-run", "battle-replay"):
        play_battle = commands.add_parser(mode)
        if mode != "battle-play":
            play_battle.add_argument("scenario", type=Path)
        play_battle.add_argument("--game-root", type=Path, default=ROOT / "windows/Space Rangers HD A War Apart")
        play_battle.add_argument("--build-manifest", type=Path)
        play_battle.add_argument("--fixture", type=Path)
        play_battle.add_argument("--map", default="Winter1_1e")
        play_battle.add_argument("--capture", action="store_true")
        play_battle.add_argument("--record", action="store_true")
        if mode == "battle-play":
            play_battle.add_argument("--panel", action="store_true")
        else:
            play_battle.set_defaults(panel=False)
        play_battle.add_argument("--fps", type=int, choices=(10, 15, 20, 30, 60))
    for mode in ("play", "run", "record", "replay", "route", "quicksave"):
        cmd = commands.add_parser(mode)
        if mode in ("run", "replay"):
            cmd.add_argument("scenario", type=Path)
        if mode == "replay":
            replay_modes = cmd.add_mutually_exclusive_group()
            replay_modes.add_argument("--cross-build", action="store_true")
            replay_modes.add_argument("--legacy-replay", action="store_true")
            cmd.add_argument("--max-lateness-ms", type=int, default=100, metavar="MS")
            cmd.add_argument("--ack-timeout-ms", type=int, default=30_000, metavar="MS")
        cmd.add_argument("--host-build", type=Path)
        if mode in ("play", "run", "record", "replay"):
            cmd.add_argument("--backend", choices=("linux", "windows"), default="linux")
        cmd.add_argument("--game-root", type=Path, default=ROOT / "windows/Space Rangers HD A War Apart")
        cmd.add_argument("--config-root", type=Path)
        cmd.add_argument("--save", type=Path, required=mode == "quicksave")
        cmd.add_argument("--seed", type=fixture_seed)
        cmd.add_argument("--allow-different-build", action="store_true")
        if mode == "route":
            cmd.add_argument("route", choices=(*CAMPAIGN_ROUTES, "arcade-tempo"))
            cmd.add_argument("--answer", action="append")
            cmd.add_argument("--quest-group", type=int, choices=range(3))
            cmd.add_argument("--quest-entry", type=int)
            cmd.add_argument("--quest-outcome", choices=("success", "failure"), default="success")
            cmd.add_argument("--save-name", default="HostView")
            cmd.add_argument("--expect-checkpoint", type=Path)
            cmd.add_argument("--capture", action="store_true")
        if mode in ("play", "record", "run"):
            cmd.add_argument("--fps", type=int, choices=(10, 15, 20, 30, 60))
        if mode in ("run", "replay"):
            display = cmd.add_mutually_exclusive_group()
            display.add_argument("--windowed", action="store_true", help="use a visible SDL window with Windows scenario input")
            display.add_argument("--background", action="store_true", help="use a hidden Windows SDL window with scenario input")
        if mode in ("play", "record"):
            cmd.add_argument("--panel", action="store_true")
        if mode == "record":
            cmd.add_argument("--after-load", action="store_true")
    battle = commands.add_parser("battle")
    battle.add_argument("--binary", type=Path, required=True)
    battle.add_argument("--fixture", type=Path, required=True)
    battle.add_argument("--capture", action="store_true")
    battle.add_argument("--game-root", type=Path, default=ROOT / "windows/Space Rangers HD A War Apart")
    visual = commands.add_parser("compare")
    visual.add_argument("reference", type=Path)
    visual.add_argument("candidate", type=Path)
    visual.add_argument("--region", type=int, nargs=4)
    visual.add_argument("--mask", type=int, nargs=4, action="append", default=[])
    visual.add_argument("--tolerance", type=int, default=0)
    visual.add_argument("--maximum-changed", type=int, default=0)
    visual.add_argument("--exact-file", action="store_true")
    visual.add_argument("--reference-spec", type=Path)
    args = parser.parse_args()
    if hasattr(args, "host_build") and args.host_build is None:
        args.host_build = (windows_session.WINDOWS_BUILD if getattr(args, "backend", None) == "windows"
                           else HOST_BUILD)
    if args.command in ("build", "battle-build"):
        try:
            if getattr(args, "backend", None) == "windows":
                return subprocess.call([sys.executable, "-B", str(ROOT / "tools/build.py"),
                                        "--target", "windows", "--jobs", str(args.jobs),
                                        "--build-dir", str(args.host_build.resolve()),
                                        "--deps-root", str(args.deps_root.resolve())], cwd=ROOT)
            return build(args) if args.command == "build" else battle_session.build(args)
        except (Unavailable, ValueError, subprocess.CalledProcessError) as error:
            parser.exit(2, f"{error}\n")
    if args.command in ("play", "record"):
        local_tk()
    if args.command == "record" and args.seed is None:
        args.seed = secrets.randbelow(2_147_483_647) + 1
    output = new_run()
    started = time.monotonic()
    print(output, flush=True)
    publish(output / "manifest.json", json.dumps({"session": output.name,
                                                 "command": args.command}) + "\n")
    report(output, {"status": "RUNNING"})
    try:
        if args.command == "record" and args.after_load and args.save is None:
            raise Unavailable("--after-load requires an explicit --save")
        if args.command in ("run", "replay"):
            document = scenario.read_document(args.scenario)
            steps = scenario.read(args.scenario, document=document)
            if args.command == "run" and document.get("kind") == "timed-input":
                raise ValueError("use replay to validate and run a recorded input sequence")
            if args.command == "replay":
                if not 1 <= args.max_lateness_ms <= 5000:
                    raise ValueError("--max-lateness-ms must be between 1 and 5000")
                if not 100 <= args.ack_timeout_ms <= 90_000:
                    raise ValueError("--ack-timeout-ms must be between 100 and 90000")
                recorded = document
                if recorded.get("kind") != "timed-input":
                    raise ValueError("replay requires a HostView input recording")
                if recorded.get("recording_type") == "diagnostic":
                    raise Unavailable(DIAGNOSTIC_LABEL)
                build_data = recorded.get("build", {})
                identity = build_data.get("replay_identity")
                if identity is None and not args.legacy_replay:
                    raise Unavailable("recording lacks a replay identity; use --legacy-replay to accept limited verification")
                if identity is not None and args.legacy_replay:
                    raise ValueError("--legacy-replay is only for recordings without a replay identity")
                if identity is not None and (not isinstance(identity, dict) or
                                             identity.get("recording_version") != recorded["version"]):
                    raise ValueError("recording format differs from the replay identity")
                args.replay_check = {"expected": identity, "mode": "legacy" if args.legacy_replay else
                                     "cross-build" if args.cross_build else "strict",
                                     "initial_screen": recorded.get("initial_screen"),
                                     "ack_timeout_ms": args.ack_timeout_ms,
                                     "result_verification": "input delivery does not prove a matching game outcome"}
                if "duration_ms" in recorded:
                    duration = recorded["duration_ms"]
                    last_sample = max((step.fields.get("at_ms", 0) for step in steps), default=0)
                    scenario.bounded(duration, last_sample, MAX_RECORDING_MS)
                    args.replay_check["duration_ms"] = duration
                if recorded.get("recording_type") == "checkpoint":
                    checkpoint = recorded.get("initial_checkpoint")
                    if (not identity or not identity.get("save") or not isinstance(checkpoint, dict) or
                            type(checkpoint.get("screen")) is not int or
                            not isinstance(checkpoint.get("state"), dict) or
                            checkpoint["state"].get("phase") != "load"):
                        raise ValueError("invalid recorded starting checkpoint")
                    args.replay_check["restore_checkpoint"] = checkpoint
                if args.legacy_replay:
                    args.replay_check["warning"] = "legacy recording: initial state is not fully verifiable"
                if recorded.get("truncated"):
                    args.replay_check["recording_truncated"] = True
                if args.cross_build:
                    args.allow_different_build = True
                args.fps = identity.get("presentation", {}).get("fps") if identity else None
                config = args.scenario.resolve().parent / "user-initial/config"
                if args.config_root is None and config.is_dir():
                    args.config_root = config
                if args.save is None and identity and identity.get("save"):
                    name = identity["save"]["name"]
                    if not isinstance(name, str) or Path(name).name != name or "\\" in name:
                        raise ValueError("invalid recorded save name")
                    args.save = config / "save" / name
                elif args.save is None and args.legacy_replay:
                    candidates = list((config / "save").glob("*.sav"))
                    if len(candidates) > 1:
                        raise Unavailable("legacy replay has several save copies; select one using --save")
                    args.save = next(iter(candidates), None)
                seed = identity.get("seed") if identity is not None else build_data.get("fixture_seed")
                if args.seed is None and seed is not None:
                    args.seed = fixture_seed(seed)
            shutil.copyfile(args.scenario, output / "scenario.json")
            return {"PASS": 0, "BLOCKED": 2, "CANCELLED": 130}.get(run_scenario(args, output, steps)["status"], 1)
        if args.command in ("play", "record"):
            result = interactive(args, output)
        elif args.command == "battle":
            result = matrixgame(args, output)
        elif args.command in ("battle-play", "battle-run", "battle-replay"):
            result = battle_session.play(args, output)
        elif args.command == "route":
            result = campaign_route(args, output)
        elif args.command == "quicksave":
            result = campaign_quicksave(args, output)
        else:
            settings = {"region": args.region, "masks": args.mask, "tolerance": args.tolerance,
                        "maximum_changed": args.maximum_changed, "exact_file": args.exact_file}
            rationale = None
            if args.reference_spec:
                configured = json.loads(args.reference_spec.read_text(encoding="utf-8"))
                if not isinstance(configured, dict) or set(configured) - {*settings, "rationale"}:
                    raise ValueError("unexpected visual reference fields")
                if any(settings.values()):
                    raise ValueError("use the reference specification or command-line comparison options")
                rationale = configured.pop("rationale", None)
                if not isinstance(rationale, str) or not rationale.strip():
                    raise ValueError("the reference needs a rationale for its region, masks or thresholds")
                settings.update(configured)
                shutil.copyfile(args.reference_spec, output / "reference.json")
            result = compare(args.reference, args.candidate, output / "diffs/difference.png", **settings)
            if rationale:
                result["rationale"] = rationale
    except Unavailable as error:
        result = {"status": "BLOCKED", "error": str(error)}
    except KeyboardInterrupt:
        result = {"status": "CANCELLED", "error": "session interrupted by the user"}
    except Exception as error:
        result = {"status": "FAIL", "error": str(error) or type(error).__name__}
    result["elapsed_ms"] = round((time.monotonic() - started) * 1000)
    report(output, result)
    return {"PASS": 0, "BLOCKED": 2, "CANCELLED": 130}.get(result["status"], 1)


if __name__ == "__main__":
    if sys.platform == "win32":
        signal.signal(signal.SIGBREAK, signal.default_int_handler)
    sys.exit(main())
