"""Launch the same native host executable in isolated interactive or CI sessions."""
from contextlib import contextmanager, ExitStack
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time
import uuid

from .input import Pad, publish
from .capture import ppm_to_png
from .reporting import report
from .assertions import completed_quests
from .scenario import SCREENS
from switch_save_preview_probe import read_header


ROOT = Path(__file__).resolve().parents[2]
RUNS = ROOT / "build/hostview/runs"
HOST_BUILD = ROOT / "build/hostview/host"
STAGE_LOG = Path("sdmc:/switch/space-rangers-hd-a-war-apart/logs")
FAILURES = ("BOOT FAILED", "FAIL HOST", "input owner cancellation failed",
            "input loop stack unwind mismatch", "HostView SDL presentation failed")
FOCUS_GRAPH = re.compile(r"controller graph scope=(\d+) selected=(\d+) count=(\d+)")


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def copy_inputs(stage, files, hashes):
    for source, target in files.items():
        target = (stage / target).resolve()
        if not target.is_relative_to(stage.resolve()):
            raise ValueError("input copy escaped the temporary profile")
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target)
        if digest(target) != hashes[source]:
            raise RuntimeError(f"input copy mismatch: {source.name}")


def verify_inputs(hashes):
    changed = [str(path) for path, sha in hashes.items() if not path.is_file() or digest(path) != sha]
    if changed:
        raise RuntimeError("original input changed: " + ", ".join(changed))


def focus_graph(text):
    for match in reversed(list(FOCUS_GRAPH.finditer(text))):
        body, marker, _ = text[match.end():].partition(f"controller graph ready scope={match[1]}\n")
        if not marker:
            continue
        pattern = rf"controller node scope={match[1]} id=(\d+) box=([-\d,]+) name=(\S*)"
        nodes = [(int(node[1]), tuple(map(int, node[2].split(","))), node[3])
                 for node in re.finditer(pattern, body)]
        if len(nodes) == int(match[3]):
            return int(match[1]), int(match[2]), nodes
    return 0, 0, []


class Unavailable(RuntimeError):
    pass


class Campaign:
    def __init__(self, process, stage, run, manifest):
        self.process, self.stage, self.run, self.manifest = process, stage, run, manifest
        self.pad = Pad(stage, process)
        self.frame = 0
        self.focus_path = stage / "focus.txt"
        self.osk_sequence = 0
        self.shutdown = None
        self.checkpoint = None
        self.observed_events = {"ArcadeStarted": 0, "LoadCompleted": 0}
        self.completed_quests = set()
        self.published_slots = {path: self.slot_identity(path)
                                for path in (stage / "user/config/save").glob("*.sav")}
        self.logs = (stage / STAGE_LOG / "perf515-stage.log", stage / STAGE_LOG / "e2e.log",
                     run / "logs/stderr.log")
        self.offset = dict.fromkeys(self.logs, 0)
        self.partial = dict.fromkeys(self.logs, b"")
        self.screen = None
        self.errors = []

    def inspect(self):
        for path in self.logs:
            if not path.is_file():
                continue
            with path.open("rb") as stream:
                stream.seek(self.offset[path])
                data = self.partial[path] + stream.read()
                self.offset[path] = stream.tell()
            lines = data.split(b"\n")
            self.partial[path] = lines.pop()
            for entry in lines:
                text = entry.decode("utf-8", errors="replace")
                if any(marker in text for marker in FAILURES):
                    self.errors.append(text)
                match = re.search(r"screen first presented id=(\d+).*width=(\d+) height=(\d+)", text)
                if match:
                    self.screen = int(match[1])
                    if self.screen == SCREENS["ArcadeBattle"]:
                        self.observed_events["ArcadeStarted"] += 1
                if text.startswith("E2E515_CHECKPOINT|"):
                    self.checkpoint = json.loads(text.split("|", 1)[1])
                    if self.checkpoint.get("phase") == "load":
                        self.observed_events["LoadCompleted"] += 1
        if self.errors:
            raise RuntimeError(self.errors[-1])

    def wait(self, check, description, ms=30_000):
        limit = time.monotonic() + ms / 1000
        while time.monotonic() < limit:
            self.inspect()
            if self.process.poll() is not None:
                raise RuntimeError(f"game exited {self.process.returncode} during {description}")
            if check():
                return
            time.sleep(0.03)
        raise TimeoutError(f"{description}: did not complete in {ms} ms")

    def focus(self):
        try:
            text = self.focus_path.read_text(encoding="utf-8")
        except FileNotFoundError:
            return ""
        _, selected, nodes = focus_graph(text)
        return next((name for index, _, name in nodes if index == selected), "")

    def osk(self):
        try:
            lines = (self.stage / "osk-request.txt").read_text(encoding="utf-8").split("\n")
        except FileNotFoundError:
            return None
        if len(lines) < 3:
            raise ValueError("incomplete game keyboard request")
        sequence, minimum, maximum = map(int, lines[0].split())
        if sequence <= self.osk_sequence:
            return None
        return sequence, minimum, maximum, lines[1], lines[2]

    def respond_to_osk(self, request, text):
        sequence, minimum, maximum, _, _ = request
        if text is not None and not minimum <= len(text.encode("utf-16-le")) // 2 <= maximum:
            raise ValueError("text length does not match the game keyboard request")
        action = "cancel" if text is None else "accept"
        publish(self.stage / "osk-response.txt", f"{sequence} {action}\n{text or ''}\n")
        self.osk_sequence = sequence

    def stop(self, *, interactive, native_stop):
        process = self.process
        if process.poll() is not None:
            self.shutdown = "native-exit" if process.returncode == 0 else "exited"
            return
        try:
            request = self.osk()
            if request is not None:
                self.respond_to_osk(request, None)
            if not interactive:
                self.pad.reset()
        except (OSError, ValueError):
            # A broken channel must not leave the game process or profile open.
            pass
        if native_stop:
            try:
                (self.stage / "stop-game").touch()
                process.wait(timeout=4)
            except (OSError, subprocess.TimeoutExpired):
                pass
        self.shutdown = "native-exit" if process.poll() == 0 else "runner-stop"
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=4)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=4)

    @staticmethod
    def slot_identity(path):
        state = path.stat()
        return state.st_ino, state.st_size, state.st_mtime_ns

    def find_save(self, description, *, new=False):
        for path in (self.stage / "user/config/save").glob("*.sav"):
            try:
                identity = self.slot_identity(path)
                if new and self.published_slots.get(path) == identity:
                    continue
                with path.open("rb") as stream:
                    fields, _ = read_header(stream.read(32_800))
                if fields[2] == description and self.slot_identity(path) == identity:
                    if new:
                        self.published_slots[path] = identity
                    return path
            except (FileNotFoundError, UnicodeError, ValueError):
                continue
        return None

    def frame_count(self):
        try:
            return int((self.stage / "frame-counter.txt").read_text(encoding="ascii"))
        except FileNotFoundError:
            return 0

    def event(self, name, description=None):
        if name == "SaveCompleted":
            return self.find_save(description, new=True)
        if name == "QuestCompleted":
            record = self.stage / "user/config/QuestComplate.dat"
            try:
                # The record can be visible while the game is still writing it.
                recent = set(completed_quests(record)) - self.completed_quests
                self.completed_quests.update(recent)
                return recent
            except (FileNotFoundError, ValueError):
                return False
        if self.observed_events[name]:
            self.observed_events[name] -= 1
            return True
        return False

    def capture(self, name, screen=None, timeout=8000):
        self.inspect()
        if screen is None:
            screen = self.screen
        if screen is None:
            raise RuntimeError("no completed game screen to capture")
        self.frame += 1
        internal = self.stage / "frames"
        publish(internal / "frame-request.txt", f"{self.frame} {screen}\n")
        metadata = internal / f"frame-{self.frame}.json"
        self.wait(metadata.is_file, f"capture {name} on screen {screen}", timeout)
        data = json.loads(metadata.read_text(encoding="utf-8"))
        if not data["complete"] or data["screen"] != screen:
            raise RuntimeError(f"capture {name} returned incomplete or unexpected frame")
        ppm_to_png(internal / f"frame-{self.frame}.ppm", self.run / "frames" / f"{name}.png",
                   (data["width"], data["height"]))
        data.update(build_id=self.manifest["build_id"], session=self.run.name,
                    focus=self.focus(), consumed_input=self.pad.consumed, renderer="native-rgb565")
        publish(self.run / "frames" / f"{name}.json", json.dumps(data) + "\n")


def checked_build(args, *, interactive=False):
    if sys.platform != "linux":
        raise Unavailable("campaign backend requires Linux/WSLg; use the Windows launcher")
    build = args.host_build.resolve()
    binary = build / "original-game-host"
    if not binary.is_file() or not (build / "report.json").is_file():
        raise Unavailable(f"verified host binary and report required under {build}")
    build_report = json.loads((build / "report.json").read_text(encoding="utf-8"))
    binary_hash = digest(binary)
    if binary_hash != build_report.get("binary_sha256"):
        raise Unavailable("host binary SHA-256 disagrees with its build report")
    revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
    header_matches = build_report.get("hostview_header_sha256") == {
        name: digest(ROOT / "port/switch/platform" / name)
        for name in ("hostview_sdl.hpp", "host_frame_capture.hpp")
    }
    if not args.allow_different_build:
        expected = build_report.get("compiled_sources_sha256", {})
        key_files = ("tools/host_game_main.cpp", "port/switch/platform/runtime_platform.cpp",
                     "port/switch/platform/win32_compat_messages.cpp",
                     "port/switch/platform/renderer_platform.cpp")
        if revision != build_report.get("git_head") or not header_matches or any(
                expected.get(name) != digest(ROOT / name) for name in key_files):
            raise Unavailable("host build differs from the current revision or HostView sources; rebuild it")
    elif interactive and not build_report.get("hostview_header_sha256"):
        raise Unavailable("this historical host binary has no interactive HostView backend")
    return binary, build_report, binary_hash, revision, header_matches


@contextmanager
def campaign(args, run, *, interactive=False):
    game = args.game_root.resolve()
    if not (game / "CFG/Main.dat").is_file() or not (game / "DATA").is_dir():
        raise Unavailable(f"missing original CFG/Main.dat or DATA under {game}")
    binary, build_report, binary_hash, revision, header_matches = checked_build(args, interactive=interactive)
    config = (args.config_root or game).resolve()
    files = {path: Path("user/config") / path.name for path in
             (config / name for name in ("CFG.TXT", "Lang.txt", "newgame.txt", "controller.ini"))
             if path.is_file()}
    if args.save:
        slot = args.save.resolve(strict=True)
        if slot.suffix.casefold() != ".sav" or not slot.is_file():
            raise ValueError("--save requires a .sav file")
        files[slot] = Path("user/config/save") / slot.name
    hashes = {path: digest(path) for path in {*files, game / "CFG/Main.dat"}}
    manifest = {"session": run.name, "binary_sha256": binary_hash,
                "build_id": build_report.get("build_id", binary_hash),
                "command": getattr(args, "command", "run"),
                "fixture_seed": getattr(args, "seed", None),
                "build_revision": build_report.get("git_head"), "checkout_revision": revision,
                "inputs": {str(path): sha for path, sha in hashes.items()},
                "game_root": str(game), "backend": "linux-sdl2" if interactive else "linux-headless"}
    publish(run / "manifest.json", json.dumps(manifest, ensure_ascii=False, indent=2) + "\n")
    with tempfile.TemporaryDirectory(prefix="rangers-hostview-", dir="/tmp") as directory, ExitStack() as stack:
        stage = Path(directory)
        (stage / "frames").mkdir()
        copy_inputs(stage, files, hashes)
        if (getattr(args, "command", None) == "record" or getattr(args, "panel", False)) and (stage / "user").is_dir():
            shutil.copytree(stage / "user", run / "user-initial")
        env = {name: value for name, value in os.environ.items()
               if not name.startswith(("E2E", "SRHD_HOSTVIEW_"))}
        env.update(E2E5_GAME_ROOT=str(game), LD_LIBRARY_PATH=str(binary.parent / "okgf"),
                   E2E515_FOCUS_SNAPSHOT=str(stage / "focus.txt"), E2E515_FOCUS_TRACE="1",
                   SRHD_HOSTVIEW_FRAMES=str(stage / "frames"), SRHD_HOSTVIEW_OSK="1",
                   SRHD_HOSTVIEW_STOP=str(stage / "stop-game"))
        if not header_matches:
            env.update(E2E511_HOST_FRAMES=str(stage / "frames"), E2E515_HOST_FRAME_CAPTURE="1")
        if getattr(args, "observe_checkpoints", False):
            env["E2E515_SAVE_CHECKPOINTS"] = "1"
        if getattr(args, "observe_frames", False):
            env["SRHD_HOSTVIEW_FRAME_COUNTER"] = str(stage / "frame-counter.txt")
        if manifest["fixture_seed"] is not None:
            env["E2E511_HOST_GENERATION_SEED"] = str(manifest["fixture_seed"])
        if interactive:
            env["SRHD_HOSTVIEW_INTERACTIVE"] = "1"
            if getattr(args, "panel", False):
                env.update(SRHD_HOSTVIEW_STATUS=str(stage / "host-status.txt"),
                           SRHD_HOSTVIEW_RESET=str(stage / "reset-input"))
            if getattr(args, "fps", None):
                env["SRHD_HOSTVIEW_FPS_LIMIT"] = str(args.fps)
            if getattr(args, "command", None) == "record":
                env["SRHD_HOSTVIEW_RECORD_RAW"] = str(stage / "input-recording.txt")
            elif getattr(args, "panel", False):
                env.update(SRHD_HOSTVIEW_RECORD_RAW=str(stage / "input-recording.txt"),
                           SRHD_HOSTVIEW_RECORD_GATE=str(stage / "record-input"))
            for name in ("SDL_VIDEODRIVER", "SDL_AUDIODRIVER"):
                if env.get(name) == "dummy":
                    env.pop(name)
        else:
            env.update(SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
            if header_matches:
                env["SRHD_HOSTVIEW_MAILBOX"] = str(stage)
            else:
                env["E2E515_HOST_PAD_MAILBOX"] = "1"
        stdout, stderr = (stack.enter_context((run / "logs" / name).open("wb"))
                          for name in ("stdout.log", "stderr.log"))
        process = subprocess.Popen([str(binary)], cwd=stage, env=env, stdout=stdout, stderr=stderr)
        session = Campaign(process, stage, run, manifest)
        try:
            yield session
        finally:
            session.stop(interactive=interactive, native_stop=header_matches)
            for path in (*session.logs[:2], session.focus_path, stage / "input-recording.txt"):
                if path.is_file():
                    shutil.copy2(path, run / "logs" / path.name)
            if (stage / "user").is_dir():
                shutil.copytree(stage / "user", run / "user", symlinks=True)
            verify_inputs(hashes)


def new_run():
    run = RUNS / uuid.uuid4().hex
    for name in ("logs", "frames", "diffs"):
        (run / name).mkdir(parents=True, exist_ok=False)
    return run


def execute(session, step, result):
    pad = session.pad
    op, fields = step.op, step.fields
    ms = fields.get("ms", 100)
    timeout = fields.get("timeout_ms", 30_000)
    session.inspect()
    if op in ("press", "down", "hold", "up"):
        keys = set(fields["buttons"])
        previous = pad.buttons.copy()
        if op == "up":
            pad.buttons -= keys
        else:
            pad.buttons |= keys
        pad.submit(timeout=timeout / 1000)
        if op in ("press", "hold"):
            time.sleep(ms / 1000)
            pad.buttons = previous
            pad.submit(timeout=timeout / 1000)
    elif op == "stick":
        side = fields["side"]
        setattr(pad, side, tuple(round(fields[key] * 32767) for key in ("x", "y")))
        pad.submit()
        if "ms" in fields:
            time.sleep(ms / 1000)
            setattr(pad, side, None)
            pad.submit()
    elif op == "sample":
        pad.buttons = set(fields["buttons"])
        pad.left = fields["left"] if any(fields["left"]) else None
        pad.right = fields["right"] if any(fields["right"]) else None
        pad.touch = fields["touch"]
        pad.submit()
    elif op in ("touch", "swipe"):
        x, y = fields["x"], fields["y"]
        pad.touch = (x, y)
        pad.submit()
        if op == "swipe":
            count = min(40, max(1, ms // 30))
            started = time.monotonic()
            for tick in range(1, count + 1):
                fraction = tick / count
                time.sleep(max(0, started + (ms / 1000) * fraction - time.monotonic()))
                pad.touch = (round(x + (fields["to_x"] - x) * fraction),
                             round(y + (fields["to_y"] - y) * fraction))
                pad.submit()
        else:
            time.sleep(ms / 1000)
        pad.touch = None
        pad.submit()
    elif op == "wait":
        time.sleep(ms / 1000)
    elif op == "wait_frames":
        initial = session.frame_count()
        session.wait(lambda: session.frame_count() >= initial + fields["count"],
                     f"{fields['count']} new completed frames", timeout)
    elif op in ("wait_screen", "assert_screen"):
        expected = fields["screen"]
        if op == "wait_screen":
            session.wait(lambda: session.screen == expected, f"screen {expected}", timeout)
        elif session.screen != expected:
            raise AssertionError(f"screen {session.screen}, expected {expected}")
    elif op in ("wait_focus", "assert_focus"):
        expected = fields["name"]
        if op == "wait_focus":
            session.wait(lambda: session.focus() == expected, f"focus {expected}", timeout)
        elif session.focus() != expected:
            raise AssertionError(f"focus {session.focus()!r}, expected {expected!r}")
    elif op == "shot":
        session.capture(fields["name"], fields.get("screen"), timeout)
        result["frames"].append(fields["name"])
    elif op in ("text", "cancel_text"):
        session.wait(lambda: session.osk() is not None, "game keyboard request", timeout)
        session.respond_to_osk(session.osk(), fields.get("value"))
    elif op == "assert_checkpoint":
        value = (session.checkpoint or {}).get(fields["field"])
        if value != fields["equals"]:
            raise AssertionError(f"checkpoint {fields['field']}: {value!r} != {fields['equals']!r}")
    elif op == "wait_save":
        session.wait(lambda: session.find_save(fields["description"], new=True),
                     f"save publication {fields['description']}", timeout)
    elif op == "wait_event":
        name = fields["event"]
        session.wait(lambda: session.event(name, fields.get("description")), name, timeout)
    elif op == "assert_save_exists" and not session.find_save(fields["description"]):
        raise AssertionError(f"save with description {fields['description']!r} is missing")
    session.inspect()
    if session.process.poll() is not None:
        raise RuntimeError(f"game exited {session.process.returncode} during {op}")


def run_scenario(args, run, steps):
    session_start = time.monotonic()
    result = {"status": "RUNNING", "steps": [], "frames": [], "last_successful_step": 0}
    args.observe_checkpoints = any(step.op == "assert_checkpoint" or
                                   step.fields.get("event") == "LoadCompleted" for step in steps)
    args.observe_frames = any(step.op == "wait_frames" for step in steps)
    report(run, result)
    try:
        with campaign(args, run) as session:
            playback_start = None
            for index, step in enumerate(steps, 1):
                if "at_ms" in step.fields:
                    if playback_start is None:
                        session.wait(lambda: session.screen is not None, "first playable frame", 60_000)
                        playback_start = time.monotonic()
                    time.sleep(max(0, playback_start + step.fields["at_ms"] / 1000 - time.monotonic()))
                started = time.monotonic()
                entry = {"index": index, "op": step.op, "fields": step.fields, "status": "RUNNING"}
                result["steps"].append(entry)
                try:
                    execute(session, step, result)
                    entry["status"] = "PASS"
                    result["last_successful_step"] = index
                except (Exception, KeyboardInterrupt) as error:
                    entry.update(status="FAIL", error=str(error) or type(error).__name__)
                    if session.screen is not None and session.process.poll() is None:
                        try:
                            session.pad.reset()
                            session.capture("failure", timeout=1500)
                            result["frames"].append("failure")
                        except (OSError, RuntimeError, ValueError):
                            pass
                    raise
                finally:
                    entry.update(elapsed_ms=round((time.monotonic() - started) * 1000),
                                 input_sent=session.pad.sent, input_consumed=session.pad.consumed,
                                 screen=session.screen, focus=session.focus(),
                                 checkpoint=session.checkpoint)
                    report(run, result)
        result.update(status="PASS", shutdown=session.shutdown, original_inputs_unchanged=True)
    except Unavailable as error:
        result.update(status="BLOCKED", error=str(error))
    except (Exception, KeyboardInterrupt) as error:
        result.update(status="FAIL", error=str(error) or type(error).__name__)
    result["elapsed_ms"] = round((time.monotonic() - session_start) * 1000)
    report(run, result)
    return result
