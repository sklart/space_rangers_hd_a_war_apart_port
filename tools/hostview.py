#!/usr/bin/env python3
"""Play or test the native Space Rangers host port."""
import argparse
import importlib.util
import json
import os
from pathlib import Path
import re
import signal
import shutil
import subprocess
import sys
import sysconfig
import time

from hostview import scenario
from hostview.capture import ppm_to_png
from hostview.input import publish
from hostview.reporting import report
from hostview.replay import recording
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


def interactive(args, output):
    result = {"status": "RUNNING", "steps": [], "frames": []}
    report(output, result)
    with campaign(args, output, interactive=True) as host:
        panel = None
        if args.panel:
            try:
                from hostview.panel import Panel
                panel = Panel(host, result, args)
            except ImportError as error:
                raise Unavailable("the developer panel requires python3-tk") from error
        while host.process.poll() is None:
            if panel:
                host.inspect()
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
                    try:
                        host.respond_to_osk(request, value)
                    except ValueError:
                        messagebox.showerror("Rangers HostView", f"{minimum}–{maximum}", parent=root)
                        continue
                    if args.command == "record" or (host.stage / "record-input").is_file():
                        with (output / "logs/osk-recording.jsonl").open("a", encoding="utf-8") as stream:
                            stream.write(json.dumps({"at": time.monotonic_ns() // 1_000_000, "value": value},
                                                    ensure_ascii=False) + "\n")
                    break
            finally:
                root.destroy()
        status = host.process.returncode
        if panel and not panel.closed:
            panel.hide()
        host.inspect()
        if status != 0:
            raise RuntimeError(f"SDL campaign exited with code {status}")
    result.update(status="PASS", exit=status)
    if args.command == "record":
        content = recording(output / "logs/input-recording.txt", output / "logs/osk-recording.jsonl")
        content["build"] = json.loads((output / "manifest.json").read_text(encoding="utf-8"))
        publish(output / "recording.json", json.dumps(content, ensure_ascii=False, indent=2) + "\n")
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    compile_host = commands.add_parser("build")
    compile_host.add_argument("--jobs", type=int, choices=(1, 2), default=2)
    compile_host.add_argument("--host-build", type=Path, default=HOST_BUILD)
    for mode in ("play", "run", "record", "replay", "route"):
        cmd = commands.add_parser(mode)
        if mode in ("run", "replay"):
            cmd.add_argument("scenario", type=Path)
        cmd.add_argument("--host-build", type=Path, default=HOST_BUILD)
        cmd.add_argument("--game-root", type=Path, default=ROOT / "windows/Space Rangers HD A War Apart")
        cmd.add_argument("--config-root", type=Path)
        cmd.add_argument("--save", type=Path)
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
        if mode in ("play", "record"):
            cmd.add_argument("--panel", action="store_true")
            cmd.add_argument("--fps", type=int, choices=(10, 15, 20, 30, 60))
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
    if args.command == "build":
        try:
            return build(args)
        except Unavailable as error:
            parser.exit(2, f"{error}\n")
    if args.command in ("play", "record"):
        local_tk()
    output = new_run()
    started = time.monotonic()
    print(output, flush=True)
    publish(output / "manifest.json", json.dumps({"session": output.name,
                                                 "command": args.command}) + "\n")
    report(output, {"status": "RUNNING"})
    try:
        if args.command in ("run", "replay"):
            steps = scenario.read(args.scenario)
            if args.command == "replay":
                recorded = json.loads(args.scenario.read_text(encoding="utf-8"))
                if recorded.get("kind") != "timed-input":
                    raise ValueError("replay requires a HostView input recording")
                config = args.scenario.resolve().parent / "user-initial/config"
                if args.config_root is None and config.is_dir():
                    args.config_root = config
                if args.save is None:
                    args.save = next(iter((config / "save").glob("*.sav")), None)
                seed = recorded.get("build", {}).get("fixture_seed")
                if args.seed is None and seed is not None:
                    args.seed = fixture_seed(seed)
            shutil.copyfile(args.scenario, output / "scenario.json")
            return {"PASS": 0, "BLOCKED": 2}.get(run_scenario(args, output, steps)["status"], 1)
        if args.command in ("play", "record"):
            result = interactive(args, output)
        elif args.command == "battle":
            result = matrixgame(args, output)
        elif args.command == "route":
            result = campaign_route(args, output)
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
    except (Exception, KeyboardInterrupt) as error:
        result = {"status": "FAIL", "error": str(error) or type(error).__name__}
    result["elapsed_ms"] = round((time.monotonic() - started) * 1000)
    report(output, result)
    return {"PASS": 0, "BLOCKED": 2}.get(result["status"], 1)


if __name__ == "__main__":
    sys.exit(main())
