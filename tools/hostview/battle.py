"""Windows MatrixGame builds and isolated interactive sessions."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time
import uuid

from .input import Pad, publish
from .provenance import digest, fingerprint, resource_identity
from .replay import DIAGNOSTIC_LABEL, MAX_RECORDING_MS, recording
from .scenario import read, read_document
from .session import Campaign, ROOT, RUNS, Unavailable, execute


BUILD_ROOT = ROOT / "build/hostview/battle"
WINDOWS_DEPS = BUILD_ROOT / "dependencies"
BATTLE_RUNTIME_LIBRARIES = ("deps/sdl2/SDL2-2.30.11/lib/x64/SDL2.dll",
                            "deps/d3dx/build/native/release/bin/x64/D3DX9_43.dll")
FIXTURE_FILES = ("CFG/robots/data.txt", "CFG/robots/iface.txt", "DATA/robots.pkg")
SCRIPT_OPERATIONS = {"press", "down", "hold", "up", "stick", "sample", "touch", "swipe", "wait",
                     "wait_frames", "shot", "assert_checkpoint", "wait_checkpoint", "assert_no_errors",
                     "mark_checkpoint", "assert_checkpoint_changed", "wait_checkpoint_delta", "touch_observed_target"}
STATE_KEYS = ("mode", "selection", "selected_robots", "paused", "robots")
RECORDED_STATE_KEYS = (*STATE_KEYS, "order", "construction_queue", "turrets_built", "fire_order", "weapon_fired")
CHECKPOINT_FIELDS = {key: bool if key == "paused" else int for key in STATE_KEYS}
CHECKPOINT_FIELDS.update(dict.fromkeys(("camera_x", "camera_y", "construction_queue", "turrets", "resources",
                                        "order", "robot_x", "robot_y", "robot_heading_x", "pointer_x",
                                        "pointer_y", "weapon_heat"), int))
CHECKPOINT_FIELDS["robot_mobile"] = bool
CHECKPOINT_FIELDS.update({"fire_pressed": bool, "fire_order": bool, "weapon_fired": bool,
                          "turrets_built": int, "ordered_robots": int})
FIXTURE_SEED = 37


def validate_replay_timing(replay, steps):
    duration = replay.get("duration_ms")
    if any(step.op != "sample" or "at_ms" not in step.fields for step in steps):
        raise ValueError("MatrixGame replay requires timestamped input samples")
    if type(duration) is not int or not steps or not steps[-1].fields["at_ms"] <= duration <= MAX_RECORDING_MS:
        raise ValueError("invalid MatrixGame recording duration")


def matches_change(state, baseline, field, minimum_delta=None):
    if field not in state:
        return False
    before, after = baseline[field], state[field]
    if minimum_delta is None:
        return before != after
    if minimum_delta > 0:
        return after - before >= minimum_delta
    return after - before <= minimum_delta


def verify_state_assertions(states, assertions):
    """Keep simultaneous observations together and require later changes to be observed."""
    cursor = 0
    baseline = None
    for assertion in assertions:
        if assertion == {"mark": True}:
            if cursor >= len(states):
                raise ValueError("MatrixGame replay has no state to mark")
            baseline = states[cursor]
            continue
        field = assertion["field"]
        if field not in CHECKPOINT_FIELDS:
            raise ValueError(f"unknown MatrixGame replay field {field}")
        if assertion.get("changed"):
            if baseline is None or field not in baseline:
                raise ValueError(f"MatrixGame replay has no marked value for {field}")
            minimum_delta = assertion.get("minimum_delta")
            matches = lambda state: matches_change(state, baseline, field, minimum_delta)
        else:
            expected = assertion["equals"]
            matches = lambda state: state.get(field) == expected
        while cursor < len(states) and not matches(states[cursor]):
            cursor += 1
        if cursor == len(states):
            raise ValueError(f"replay did not observe the recorded {field} state")


def recorded_states(log):
    observations = []
    previous = None
    marker = "HOSTVIEW_BATTLE_STATE "
    for line in log.splitlines():
        if not line.startswith(marker):
            continue
        row = json.loads(line[len(marker):])
        state = {key: row[key] for key in RECORDED_STATE_KEYS if key in row}
        if state != previous:
            observations.append({"game_time_ms": row["time"], **state})
            previous = state
    return observations


class BattleSession:
    wait = Campaign.wait

    def __init__(self, process, stage, run, *, track_states=False):
        self.process, self.stage, self.run = process, stage, run
        self.pad = Pad(stage, process)
        self.events_pinned = True
        self.sample_ack_ms = 5000
        self.checkpoint = None
        self.observed_states = []
        self.track_states = track_states
        self.offset = 0
        self.shots = {}

    def inspect(self):
        with (self.run / "logs/stdout.log").open("rb") as stream:
            stream.seek(self.offset)
            for line in stream:
                if not line.endswith(b"\n"):
                    break
                self.offset += len(line)
                if line.startswith(b"HOSTVIEW_BATTLE_STATE "):
                    self.checkpoint = json.loads(line.split(b" ", 1)[1])
                    if self.track_states:
                        state = {key: self.checkpoint[key] for key in CHECKPOINT_FIELDS if key in self.checkpoint}
                        if not self.observed_states or self.observed_states[-1] != state:
                            self.observed_states.append(state)

    def frame_count(self):
        return (self.checkpoint or {}).get("frames", 0)

    def capture(self, name, screen, timeout):
        if screen is not None:
            raise ValueError("MatrixGame captures use the current battle screen")
        previous = len(list(self.stage.glob("map-frame-*.png")))
        (self.stage / "frame-request").touch()
        self.wait(lambda: len(list(self.stage.glob("map-frame-*.png"))) > previous,
                  f"battle capture {name}", timeout)
        self.shots[previous] = name

    def state(self):
        self.inspect()
        return {key: self.checkpoint[key] for key in STATE_KEYS}

    def capture_diagnostic(self, name):
        if self.checkpoint is None or self.process.poll() is not None:
            return
        while name in self.shots.values():
            name += "-diagnostic"
        self.capture(name, None, 3000)


def drive(session, steps, replay, result):
    session.wait(lambda: session.checkpoint, "original MatrixGame loaded", 120_000)
    initial = session.state()
    if replay and initial != replay["initial_state"]:
        raise ValueError("MatrixGame initial state differs from the recording")
    started = time.monotonic()
    lateness = 0.0
    before = None
    for index, step in enumerate(steps, 1):
        target = None
        if "at_ms" in step.fields:
            target = started + step.fields["at_ms"] / 1000
            time.sleep(max(0, target - time.monotonic()))
        entry = {"index": index, "op": step.op}
        if target is not None:
            dispatched = max(0.0, time.monotonic() - target)
            lateness = max(lateness, dispatched)
            entry["input_lateness_ms"] = round(dispatched * 1000)
        previous_submission = session.pad.submitted_at
        try:
            initial_neutral = (replay and index == 1 and step.op == "sample" and
                               not step.fields["buttons"] and not any(step.fields["left"]) and
                               not any(step.fields["right"]) and step.fields["touch"] is None)
            if step.op == "mark_checkpoint":
                session.inspect()
                before = session.checkpoint.copy()
                evidence = None
            elif step.op in ("assert_checkpoint_changed", "wait_checkpoint_delta"):
                session.inspect()
                name = step.fields["field"]
                if not before or name not in before:
                    raise ValueError(f"{name} has no marked checkpoint")
                minimum_delta = step.fields.get("minimum_delta")
                if step.op == "wait_checkpoint_delta":
                    session.wait(lambda: matches_change(session.checkpoint, before, name, minimum_delta),
                                 f"{name} changes by {minimum_delta} from the marked checkpoint",
                                 step.fields.get("timeout_ms", 30000))
                elif not matches_change(session.checkpoint, before, name):
                    raise ValueError(f"{name} did not change since the marked checkpoint")
                evidence = {"field": name, "before": before[name], "after": session.checkpoint[name]}
            elif step.op == "touch_observed_target":
                name = step.fields["target"]

                def visible_target():
                    point = session.checkpoint.get("targets", {}).get(name)
                    return point if point is not None and min(point) >= 0 else None

                point = session.wait(
                    visible_target, f"visible {name}", step.fields.get("timeout_ms", 30000))
                session.pad.touch = point
                session.pad.submit()
                time.sleep(step.fields.get("ms", 100) / 1000)
                session.pad.touch = None
                session.pad.submit()
                evidence = {"target": name, "point": point}
            else:
                evidence = execute(session, step, result) if not initial_neutral else None
            entry["status"] = "PASS"
            if evidence:
                entry["evidence"] = evidence
        except Exception as error:
            entry.update(status="FAIL", error=str(error))
            raise
        finally:
            submitted = session.pad.submitted_at
            if target is not None and submitted is not None and submitted != previous_submission:
                dispatched = max(0.0, submitted - target)
                lateness = max(lateness, dispatched)
                entry["input_lateness_ms"] = round(dispatched * 1000)
                if session.pad.consumed == session.pad.sequence:
                    entry["input_ack_ms"] = round((time.monotonic() - submitted) * 1000)
            result["steps"].append(entry)
    if replay:
        duration = replay["duration_ms"]
        previous = steps[-1].fields["at_ms"]
        until = started + duration / 1000
        if until > time.monotonic():
            session.wait(lambda: time.monotonic() >= until, "recorded hold after the final input",
                         max(1000, duration - previous + 1000))
    final = session.state()
    if replay:
        result["timing"] = {"max_lateness_ms": round(lateness * 1000), "tolerance_ms": 100}
        result["replay"] = {"initial_state": initial, "final_state": final}
        if final != replay["final_state"] or initial == final:
            raise ValueError("replay did not reproduce a changed game state")
        verify_state_assertions(session.observed_states, replay.get("assertions", []))
        if lateness > .1:
            raise ValueError("MatrixGame replay exceeded its input timing tolerance")
    return initial, final


def windows_only():
    if sys.platform != "win32":
        raise Unavailable("MatrixGame D3D9 uses Windows Python")


def build(args):
    windows_only()
    dependencies = args.deps_root.resolve()
    required = ("deps/d3dx/build/native/include/d3dx9.h",
                "deps/d3dx/build/native/release/lib/x64/d3dx9.lib",
                "deps/sdl2/SDL2-2.30.11/include/SDL.h", "deps/sdl2/SDL2-2.30.11/lib/x64/SDL2.lib",
                "audio-libs/prefix/include/vorbis/vorbisfile.h", "audio-libs/prefix/lib/vorbisfile.lib",
                "audio-libs/prefix/lib/vorbis.lib", "audio-libs/prefix/lib/ogg.lib",
                "source-deps-retry/libpng-1.6.48/png.h", "image-libs/png/libpng16_static.lib",
                "source-deps/libjpeg-turbo-3.1.0/src/jpeglib.h", "image-libs/jpeg/jpeg-static.lib",
                "source-deps-retry/zlib-1.3.2/zlib.h", "image-libs/zlib/zs.lib", *BATTLE_RUNTIME_LIBRARIES)
    missing = [name for name in required if not (dependencies / name).is_file()]
    if missing:
        raise Unavailable(f"Windows dependencies are incomplete under {dependencies}; "
                          f"supply --deps-root ({', '.join(missing)})")
    host_report = args.host_build.resolve() / "report.json"
    if not host_report.is_file():
        raise Unavailable("run hostview build before preparing MatrixGame")
    host = json.loads(host_report.read_text(encoding="utf-8"))
    if host.get("hostview_protocol", 0) < 3:
        raise Unavailable("the host source report must be rebuilt from the current checkout")
    output = BUILD_ROOT / uuid.uuid4().hex
    print(output, flush=True)

    def run(script, *arguments):
        subprocess.run([sys.executable, "-B", str(ROOT / "tools" / script), *map(str, arguments)],
                       cwd=ROOT, check=True, creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS)

    native = output / "native"
    rangers = output / "rangers"
    okgf = output / "okgf"
    linked = output / "linked"
    run("matrixgame_reference_native_run_build.py", "--product", "--jobs", args.jobs, "--output", native,
        "--deps-root", dependencies)
    run("matrixgame_reference_okgf_build.py", "--product", "--jobs", args.jobs, "--output", okgf,
        "--deps-root", dependencies)
    windows_okgf = json.loads((okgf / "result.json").read_text(encoding="utf-8"))["source_preparation"]
    if windows_okgf != host["source_preparation"]["okgf"]:
        raise ValueError("Windows OKGF sources differ from the checked host build")
    run("matrixgame_reference_rangers_objects.py", "--jobs", args.jobs, "--output", rangers,
        "--host-report", host_report, "--matrixlib-source", native / "core/prepared-source",
        "--deps-root", dependencies)
    run("matrixgame_reference_frun_link.py", "--output", linked, "--engine", native,
        "--rangers", rangers, "--okgf", okgf / "okgf.lib", "--deps-root", dependencies)
    register_build(linked, host_report, dependencies)
    return 0


def register_build(linked, host_report, dependencies):
    binary = linked / "gov-frun.exe"
    link_report = linked / "result.json"
    if not json.loads(link_report.read_text(encoding="utf-8"))["status"].startswith("PASS"):
        raise ValueError("the Windows MatrixGame link did not pass")
    if not linked.resolve().is_relative_to(BUILD_ROOT.resolve()):
        raise ValueError("the Windows MatrixGame build is outside the HostView build directory")
    libraries = {}
    for relative in BATTLE_RUNTIME_LIBRARIES:
        path = dependencies / relative
        local = linked / path.name
        shutil.copyfile(path, local)
        libraries[local.name] = digest(local)
    identity = {"binary_sha256": digest(binary), "libraries": libraries,
                "build_report_sha256": digest(link_report),
                "host_report_sha256": digest(host_report)}
    manifest = dict(identity, build_id=fingerprint(identity), binary=binary.relative_to(BUILD_ROOT).as_posix())
    publish(linked / "manifest.json", json.dumps(manifest, indent=2) + "\n")
    publish(BUILD_ROOT / "current.json", json.dumps(manifest, indent=2) + "\n")


def play(args, output):
    windows_only()
    selection = args.build_manifest or BUILD_ROOT / "current.json"
    if not selection.is_file():
        raise Unavailable(f"no MatrixGame build manifest at {selection}")
    build_manifest = json.loads(selection.read_text(encoding="utf-8"))
    binary = (BUILD_ROOT / build_manifest["binary"]).resolve()
    if not binary.is_relative_to(BUILD_ROOT.resolve()):
        raise ValueError("MatrixGame binary is outside its build directory")
    hashes = {binary: build_manifest["binary_sha256"],
              binary.parent / "result.json": build_manifest["build_report_sha256"]}
    for name in ("SDL2.dll", "D3DX9_43.dll"):
        hashes[binary.with_name(name)] = build_manifest["libraries"][name]
    game = args.game_root.resolve(strict=True)
    fixture = (args.fixture or game).resolve(strict=True)
    required = [game / "CFG/Main.dat", *(fixture / name for name in FIXTURE_FILES)]
    if any(not path.is_file() for path in required):
        raise Unavailable("select the original game and a fixture containing CFG/robots and DATA/robots.pkg")
    if not re.fullmatch(r"[a-zA-Z0-9_]+", args.map):
        raise ValueError("the map must be an original map name without a path or extension")
    for path in required:
        hashes[path] = digest(path)
    if any(digest(path) != expected for path, expected in hashes.items()):
        raise ValueError("MatrixGame runtime input does not match the recorded SHA-256")
    cache = RUNS.parent / "resource-manifests"
    data = {"game": resource_identity(game, cache), "fixture": resource_identity(fixture, cache)}
    manifest = dict(build_manifest, session=output.name, backend="windows-d3d9", map=args.map,
                    entry="prepared-government-battle", resources=data,
                    inputs={str(path): checksum for path, checksum in hashes.items()},
                    render_size=[1024, 768], window_size=[1280, 720], fps_limit=args.fps)
    setting_paths = (game / "CFG.TXT", game / "Lang.txt")
    settings = {path.name: digest(path) if path.is_file() else None for path in setting_paths}
    manifest["settings"] = settings
    manifest["seed"] = FIXTURE_SEED
    identity = {key: manifest[key] for key in ("build_id", "backend", "map", "entry", "resources",
                                               "render_size", "fps_limit", "settings", "seed")}
    document = None
    steps = []
    replay = None
    if args.command in ("battle-run", "battle-replay"):
        document = read_document(args.scenario)
        steps = read(args.scenario, document=document, checkpoint_fields=CHECKPOINT_FIELDS)
        if any(step.op not in SCRIPT_OPERATIONS for step in steps):
            raise ValueError("scenario operation is unavailable in MatrixGame")
        shutil.copyfile(args.scenario, output / "scenario.json")
        if args.command == "battle-replay":
            replay = document
            if (document.get("recording_type") != "matrixgame-fixture" or
                    document.get("kind") != "timed-input" or document.get("truncated")):
                raise Unavailable("the MatrixGame recording has no verified fixture state")
            if document.get("battle_identity") != identity:
                raise ValueError("MatrixGame replay game, fixture, settings or build differs")
            validate_replay_timing(document, steps)
        elif document.get("kind") == "timed-input":
            raise ValueError("use battle-replay for timed input recordings")
    publish(output / "manifest.json", json.dumps(manifest, ensure_ascii=False, indent=2) + "\n")
    child = output / "matrixgame"
    child.mkdir()
    stop = child / "stop-game"
    env = {name: value for name, value in os.environ.items()
           if not name.startswith(("SRHD_HOSTVIEW_", "SRHD_TEST_"))}
    env.update(SRHD_HOSTVIEW_STOP=str(stop), SRHD_HOSTVIEW_BATTLE_MAP=args.map,
               E2E511_HOST_GENERATION_SEED=str(FIXTURE_SEED))
    if steps:
        env["SRHD_HOSTVIEW_MAILBOX"] = str(child)
    if args.panel or args.record:
        env["SRHD_HOSTVIEW_BATTLE_STATUS"] = str(child)
    if args.capture:
        env["SRHD_HOSTVIEW_BATTLE_FRAMES"] = "1"
    if args.fps:
        env["SRHD_HOSTVIEW_FPS_LIMIT"] = str(args.fps)
    samples = output / "logs/input-recording.txt"
    if args.record:
        env["SRHD_HOSTVIEW_RECORD_RAW"] = str(samples)
    stopped = False
    result = {"steps": [], "frames": []}
    states = None
    error = ""
    battle = None
    with (output / "logs/stdout.log").open("wb") as stdout, (output / "logs/stderr.log").open("wb") as stderr:
        process = subprocess.Popen([str(binary), str(child), str(game), str(fixture), "--interactive"],
                                   cwd=child, env=env, stdout=stdout, stderr=stderr,
                                   creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
        try:
            if steps:
                battle = BattleSession(process, child, output, track_states=replay is not None)
                states = drive(battle, steps, replay, result)
                battle.pad.reset()
                battle.capture_diagnostic("battle-final")
            elif args.panel:
                from .panel import battle_panel
                battle_panel(BattleSession(process, child, output), manifest, stop)
                process.wait(timeout=15)
            else:
                process.wait()
        except KeyboardInterrupt:
            stopped = True
        except Exception as failure:
            error = str(failure)
            if battle is not None:
                try:
                    battle.capture_diagnostic("battle-error")
                except (OSError, RuntimeError, ValueError) as capture_error:
                    result["diagnostic_capture_error"] = str(capture_error)
        finally:
            if process.poll() is None:
                stop.touch()
                try:
                    process.wait(timeout=15)
                except subprocess.TimeoutExpired:
                    process.terminate()
                    process.wait(timeout=10)
    if (any(digest(path) != expected for path, expected in hashes.items()) or
            settings != {path.name: digest(path) if path.is_file() else None for path in setting_paths} or
            data != {"game": resource_identity(game, cache), "fixture": resource_identity(fixture, cache)}):
        raise ValueError("a MatrixGame input changed during the session")
    log = (output / "logs/stdout.log").read_text(encoding="utf-8", errors="replace")
    frames = re.search(r"HOSTVIEW_BATTLE rendered_frames=(\d+) elapsed_ms=(\d+)", log)
    window = re.search(r"HOSTVIEW_BATTLE_VIEW (\d+) (\d+) (\d+) (\d+) (\d+) (\d+)", log)
    if window:
        width, height, x, y, viewport_width, viewport_height = map(int, window.groups())
        result["window"] = {"client": [width, height], "viewport": [x, y, viewport_width, viewport_height]}
    captures = []
    capture_rows = re.findall(r"^HOSTVIEW_BATTLE_CAPTURE (\d+) (\d+) (\S+) (\S+) (-?\d+) (\d+)"
                              r"(?: (-?\d+) (\S+) (\S+) (-?\d+))?$",
                              log, re.MULTILINE)
    paths = sorted(child.glob("map-frame-*.png"), key=lambda path: int(path.stem.rsplit("-", 1)[1]))
    for index, (path, row) in enumerate(zip(paths, capture_rows)):
        name = battle.shots.get(index, path.stem) if battle else path.stem
        target = output / "frames" / (name + ".png")
        path.replace(target)
        captures.append(target.stem)
        frame, context, x, y, selection, buttons, selected_type, selected_x, selected_y, order = row
        meta = {key: manifest[key] for key in ("build_id", "backend", "map", "render_size")}
        meta.update(frame=int(frame), context=int(context), camera=[float(x), float(y)],
                    selection=int(selection), buttons=int(buttons))
        if selected_type:
            kind = int(selected_type)
            player_order = int(order)
            meta["selected_object"] = ({"type": kind, "position": [float(selected_x), float(selected_y)]}
                                       if kind >= 0 else None)
            meta["player_order"] = player_order if player_order >= 0 else None
        publish(target.with_suffix(".json"), json.dumps(meta) + "\n")
    clean = "original_campaign_UI_script_host_cleanup=PASS" in log
    ready = "HOSTVIEW_BATTLE ready" in log
    if args.record and samples.is_file() and samples.stat().st_size:
        end = re.search(r"^HOSTVIEW_BATTLE recording_end_ms=(\d+)$", log, re.MULTILINE)
        recorded = recording(samples, end_at_ms=int(end[1]) if end else None)
        recorded.update(recording_type="diagnostic", recording_warning=DIAGNOSTIC_LABEL, build=manifest,
                        observations=recorded_states(log))
        state_assertions = ("assert_checkpoint", "wait_checkpoint")
        if states and not error and states[0] != states[1] and any(
                item["op"] in state_assertions and "evidence" in item for item in result["steps"]):
            assertions = []
            for step in steps:
                if step.op in state_assertions:
                    assertions.append({key: step.fields[key] for key in ("field", "equals")})
                elif step.op == "mark_checkpoint":
                    assertions.append({"mark": True})
                elif step.op in ("assert_checkpoint_changed", "wait_checkpoint_delta"):
                    assertion = {"field": step.fields["field"], "changed": True}
                    if "minimum_delta" in step.fields:
                        assertion["minimum_delta"] = step.fields["minimum_delta"]
                    assertions.append(assertion)
            recorded.update(recording_type="matrixgame-fixture", battle_identity=identity,
                            initial_state=states[0], final_state=states[1], assertions=assertions)
            recorded.pop("recording_warning")
        publish(output / "recording.json", json.dumps(recorded, ensure_ascii=False, indent=2) + "\n")
    passed = (process.returncode == 0 and clean and ready and frames and int(frames[1]) > 0
              and len(paths) == len(capture_rows) and (captures or not args.capture)
              and (not args.record or (output / "recording.json").is_file()) and not error)
    return {**result, "status": "CANCELLED" if stopped else "PASS" if passed else "FAIL",
            "backend": "windows-d3d9", "exit_code": process.returncode, "cleanup_observed": clean,
            "rendered_frames": int(frames[1]) if frames else 0, "frames": captures,
            "original_inputs_unchanged": True,
            "states": states, "last_checkpoint": battle.checkpoint if battle else None,
            "error": error if error else
            "" if passed or stopped else "MatrixGame did not complete a visible session and cleanup"}
