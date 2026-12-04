"""Launch the same native host executable in isolated interactive or CI sessions."""
from contextlib import contextmanager, ExitStack
import errno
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
from .assertions import committed_save, completed_quests
from .scenario import ARCADE_FIELDS, SCREENS
from .provenance import BUILD_FIELDS, digest, replay_differences, replay_identity, runtime_env
from switch_save_preview_probe import read_header


ROOT = Path(__file__).resolve().parents[2]
BACKGROUND_WINDOW_POLICY = "hidden-campaign-and-matrixgame"
RUNS = ROOT / "build/hostview/runs"
HOST_BUILD = ROOT / "build/hostview/host"
STAGING_ROOT = Path("/tmp")
STAGE_LOG = Path("sdmc:/switch/space-rangers-hd-a-war-apart/logs")
FAILURES = ("BOOT FAILED", "FAIL HOST", "input owner cancellation failed",
            "input loop stack unwind mismatch", "HostView SDL presentation failed")
FOCUS_GRAPH = re.compile(r"controller graph scope=(\d+) selected=(\d+) count=(\d+)(?: screen=(\d+))?")
ARCADE_STATE = re.compile(r"^arcade state view=(\d+) autopilot=([01]) paused=([01]) ticks=(\d+)$", re.M)
QUEST_ANSWER = re.compile(r"^quest answer id=(\d+) utf16=([0-9a-f]+)$", re.M)
QUEST_PAGE = re.compile(r"^quest page utf16=([0-9a-f]*)$", re.M)


def quest_text(encoded):
    text = bytes.fromhex(encoded).decode("utf-16be", errors="replace")
    return re.sub(r"<[^>]*>", "", text).lstrip(" -\r\n\t")


def sharing_collision(error):
    return sys.platform == "win32" and (error.errno == errno.EACCES or getattr(error, "winerror", None) == 32)


@contextmanager
def temporary_profile(parent):
    profile = tempfile.TemporaryDirectory(prefix="rangers-hostview-", dir=parent)
    try:
        yield Path(profile.name)
    finally:
        deadline = time.monotonic() + 4
        while True:
            try:
                profile.cleanup()
                break
            except OSError as error:
                if not sharing_collision(error):
                    raise
                if time.monotonic() >= deadline:
                    print(f"HostView retained a locked temporary profile: {profile.name}", file=sys.stderr)
                    break
                time.sleep(0.1)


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


def focus_graph(text, screen=None):
    for match in reversed(list(FOCUS_GRAPH.finditer(text))):
        if screen is not None and match[4] != str(screen):
            continue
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
        self.osk_submitted_at = None
        self.sample_ack_ms = 30_000
        self.shutdown = None
        self.checkpoint = None
        self.observed_events = {"ArcadeStarted": 0, "LoadCompleted": 0, "BattleEntered": 0, "BattleReturned": 0}
        self.event_floor = self.observed_events.copy()
        self.delivered_events = self.observed_events.copy()
        self.save_transactions = {}
        self.save_trace = []
        self.delivered_save_status = set()
        self.save_floor = 0
        self.trusted_quests = set()
        self.quest_floor = self.quest_state()
        self.delivered_quests = set()
        self.events_pinned = False
        windows = manifest.get("backend") == "windows-sdl2"
        log_root = stage / ("logs" if windows else STAGE_LOG)
        self.logs = (log_root / "perf515-stage.log", log_root / "e2e.log",
                     run / "logs/stderr.log")
        self.battle_active = False
        self.battle_state = None
        self.arcade_context = None
        self.government_battle = None
        self.recorded_observations = [] if manifest.get("command") == "record" else None
        self.observations_truncated = False
        if windows:
            self.logs += (run / "logs/stdout.log",)
        self.offset = dict.fromkeys(self.logs, 0)
        self.partial = dict.fromkeys(self.logs, b"")
        self.screen = None
        self.initial_screen = None
        self.errors = []

    def observe_recording(self, event, **data):
        if self.recorded_observations is None:
            return
        if len(self.recorded_observations) == 8192:
            self.observations_truncated = True
            return
        self.recorded_observations.append(
            {"observed_at": time.monotonic_ns() // 1_000_000, "event": event, **data})

    def inspect(self):
        for path in self.logs:
            try:
                if not path.is_file():
                    continue
                with path.open("rb") as stream:
                    stream.seek(self.offset[path])
                    data = self.partial[path] + stream.read()
                    self.offset[path] = stream.tell()
            except OSError as error:
                # DrvFS can briefly report ENODATA while the process appends.
                # Keep the byte cursor so the same events are inspected next poll.
                if error.errno in (errno.ENOENT, errno.ENODATA) or sharing_collision(error):
                    continue
                raise
            lines = data.split(b"\n")
            self.partial[path] = lines.pop()
            for entry in lines:
                text = entry.removesuffix(b"\r").decode("utf-8", errors="replace")
                if any(marker in text for marker in FAILURES):
                    self.errors.append(text)
                match = re.search(r"screen first presented id=(\d+).*width=(\d+) height=(\d+)", text)
                if match:
                    self.screen = int(match[1])
                    self.observe_recording("ScreenPresented", screen=self.screen)
                    if self.initial_screen is None:
                        self.initial_screen = self.screen
                    if self.screen == SCREENS["ArcadeBattle"]:
                        self.observed_events["ArcadeStarted"] += 1
                if text.startswith("E2E515_CHECKPOINT|"):
                    self.checkpoint = json.loads(text.split("|", 1)[1])
                    self.observe_recording("CampaignCheckpoint", state=self.checkpoint.copy())
                    if self.checkpoint.get("phase") == "load":
                        self.observed_events["LoadCompleted"] += 1
                if text.startswith("SRHD_HOSTVIEW_SAVE|") and path == self.logs[2]:
                    self.observe_save(text)
                if path == self.logs[1]:
                    if text.endswith("HOSTVIEW MatrixGame took presentation"):
                        self.battle_active = True
                        self.observed_events["BattleEntered"] += 1
                        self.observe_recording("BattleEntered", battle=self.observed_events["BattleEntered"])
                    elif text.endswith("HOSTVIEW campaign regained presentation"):
                        self.battle_active = False
                        self.battle_state = None
                        self.observed_events["BattleReturned"] += 1
                        self.observe_recording("BattleReturned", battle=self.observed_events["BattleReturned"])
                elif len(self.logs) == 4 and path == self.logs[3]:
                    if self.battle_active and text.startswith("HOSTVIEW_BATTLE_STATE "):
                        previous = self.battle_state or {}
                        self.battle_state = json.loads(text.partition(" ")[2])
                        fields = ("mode", "paused", "victory", "defeat", "statistics")
                        if any(previous.get(key) != self.battle_state.get(key) for key in fields):
                            self.observe_recording("BattleContext", state=self.battle_state.copy())
                    elif text == "HOSTVIEW_BATTLE ready":
                        self.observe_recording("BattleReady")
                    elif text.startswith("HOSTVIEW_BATTLE rendered_frames="):
                        self.battle_state = None
                        self.observe_recording("BattleEnded")
                    elif text.startswith("HOSTVIEW_GOV_BATTLE_RESULT "):
                        self.government_battle = json.loads(text.partition(" ")[2])
                        self.observe_recording("GovernmentBattleResult", state=self.government_battle.copy())
        if self.recorded_observations is not None:
            arcade = self.visible_arcade_state()
            if arcade:
                context = {key: arcade[key] for key in ARCADE_FIELDS}
                if context != self.arcade_context:
                    self.arcade_context = context
                    self.observe_recording("ArcadeContext", state=arcade)
            elif self.screen != SCREENS["ArcadeBattle"]:
                self.arcade_context = None
        if self.errors:
            raise RuntimeError(self.errors[-1])

    def wait(self, check, description, ms=30_000):
        limit = time.monotonic() + ms / 1000
        while time.monotonic() < limit:
            self.inspect()
            if self.process.poll() is not None:
                raise RuntimeError(f"game exited {self.process.returncode} during {description}")
            observed = check()
            if observed:
                return observed
            time.sleep(0.03)
        raise TimeoutError(f"{description}: did not complete in {ms} ms")

    def battle_after_input(self):
        state = self.battle_state
        if self.battle_active and state and state.get("input_sequence", -1) >= (self.pad.consumed or 0):
            return state
        return {}

    def focus_snapshot(self):
        try:
            return self.focus_path.read_text(encoding="utf-8")
        except OSError as error:
            if error.errno == errno.ENOENT or sharing_collision(error):
                return ""
            raise

    def visible_arcade_state(self):
        if self.screen != SCREENS["ArcadeBattle"]:
            return {}
        snapshot = self.focus_snapshot()
        if not focus_graph(snapshot, self.screen)[0]:
            return {}
        match = ARCADE_STATE.search(snapshot)
        if not match:
            return {}
        view, autopilot, paused, ticks = map(int, match.groups())
        return {"view": view, "autopilot": bool(autopilot), "paused": bool(paused), "ticks": ticks}

    def visible_quest_answers(self):
        if self.screen != SCREENS["TextQuest"]:
            return None
        snapshot = self.focus_snapshot()
        _, _, nodes = focus_graph(snapshot, self.screen)
        page = QUEST_PAGE.search(snapshot)
        if not nodes or page is None:
            return None
        labels = {int(identity): quest_text(encoded) for identity, encoded in QUEST_ANSWER.findall(snapshot)}
        answers = [(labels[identity], box) for identity, box, _ in nodes if identity in labels]
        return (quest_text(page[1]), answers) if answers else None

    def focus(self):
        if self.manifest.get("focus_screen_binding") and self.screen is None:
            return ""
        screen = self.screen if self.manifest.get("focus_screen_binding") else None
        _, selected, nodes = focus_graph(self.focus_snapshot(), screen)
        return next((name for index, _, name in nodes if index == selected), "")

    def control_box(self, name):
        screen = self.screen if self.manifest["focus_screen_binding"] else None
        _, _, nodes = focus_graph(self.focus_snapshot(), screen)
        return next((box for _, box, label in nodes if label == name), None)

    def osk(self):
        try:
            lines = (self.stage / "osk-request.txt").read_text(encoding="utf-8").split("\n")
        except OSError as error:
            if error.errno == errno.ENOENT or sharing_collision(error):
                return None
            raise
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
        self.osk_submitted_at = time.monotonic()
        self.osk_sequence = sequence
        self.observe_recording("KeyboardResponse", sequence=sequence, accepted=text is not None)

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

    def find_save(self, description):
        for path in (self.stage / "user/config/save").glob("*.sav"):
            try:
                identity = self.slot_identity(path)
                with path.open("rb") as stream:
                    fields, _ = read_header(stream.read(32_800))
                if fields[2] == description and self.slot_identity(path) == identity:
                    return path
            except (FileNotFoundError, UnicodeError, ValueError):
                continue
        return None

    def frame_count(self):
        if self.battle_active:
            return self.battle_after_input().get("frames")
        try:
            return int((self.stage / "frame-counter.txt").read_text(encoding="ascii"))
        except FileNotFoundError:
            return 0
        except OSError as error:
            if sharing_collision(error):
                return None
            raise

    def observe_save(self, line):
        _, operation, status, encoded, size, crc, *rotation = line.split("|")
        operation = int(operation)
        slot = bytes.fromhex(encoded).decode("utf-8")
        if not slot or Path(slot).name != slot or "\\" in slot or not slot.endswith(".sav"):
            return
        prior = self.save_transactions.get(slot)
        if status == "started" and (prior is None or operation > prior["operation"]):
            self.save_transactions[slot] = {"operation": operation, "status": status, "slot": slot}
            self.save_trace.append(self.save_transactions[slot].copy())
            self.observe_recording("Save", operation=operation, status=status, slot=slot)
        elif prior and prior["operation"] == operation and prior["status"] == "started":
            if status == "recovered-prior":
                prior["recovered_prior"] = True
                self.save_trace.append(dict(prior, status=status))
                self.observe_recording("Save", operation=operation, status=status, slot=slot)
                return
            if status not in ("committed", "rejected", "restored"):
                return
            if rotation:
                transaction, snapshots = rotation
                entries = snapshots.split(",")
                if (status != "committed" or slot != "QuickSave.sav" or
                        not re.fullmatch(r"txn-\d{2}", transaction) or not 1 <= len(entries) <= 32 or
                        any(not re.fullmatch(r"-|\d+:[0-9a-f]{1,8}", entry) for entry in entries)):
                    raise ValueError("invalid native quicksave rotation receipt")
                originals = []
                for entry in entries:
                    size_s, _, crc_s = entry.partition(":")
                    originals.append((int(size_s), int(crc_s, 16)) if crc_s else None)
                prior["rotation"] = {"transaction": transaction, "originals": originals}
            prior.update(status=status, bytes=int(size), crc32=int(crc, 16))
            self.save_trace.append(prior.copy())
            self.observe_recording("Save", operation=operation, status=status, slot=slot,
                                   bytes=prior["bytes"], crc32=prior["crc32"])

    def quest_state(self):
        try:
            self.trusted_quests = set(completed_quests(self.stage / "user/config/QuestComplate.dat"))
        except (FileNotFoundError, ValueError):
            pass
        return self.trusted_quests

    def mark_events(self):
        self.event_floor = self.observed_events.copy()
        self.save_floor = max((item["operation"] for item in self.save_transactions.values()), default=0)
        self.quest_floor = self.quest_state()

    def saved_event(self, description=None, slot=None):
        for item in self.save_transactions.values():
            if item["operation"] <= self.save_floor or item["status"] != "committed" or item.get("delivered"):
                continue
            if slot is not None and item["slot"] != slot:
                continue
            _, published = self.verify_save_transaction(item)
            if description is None or published["description"] == description:
                item["delivered"] = True
                return {"operation": item["operation"], "slot": item["slot"], **published}
        return None

    def verify_save_transaction(self, item):
        path = self.stage / "user/config/save" / item["slot"]
        if path.is_symlink() or not path.is_file():
            raise ValueError("committed save file is missing or unsafe")
        identity = self.slot_identity(path)
        published = committed_save(path, item["bytes"], item["crc32"])
        if self.slot_identity(path) != identity:
            raise ValueError("committed save file changed during verification")
        if "rotation" in item:
            published["rotation"] = self.verify_rotation(path.parent, item["rotation"])
        return path, published

    def verify_rotation(self, saves, receipt):
        root = saves / ".e2e4-quicksave-backups"
        transaction = root / receipt["transaction"]
        if any(path.is_symlink() or not path.is_dir() for path in (root, transaction)):
            raise ValueError("quicksave backup directory is missing or unsafe")
        expected = {"manifest", "committed"}
        originals = receipt["originals"]
        verified = []

        def verify(path, fingerprint):
            if fingerprint is None:
                if os.path.lexists(path):
                    raise ValueError(f"unexpected quicksave file: {path.name}")
                return None
            if path.is_symlink() or not path.is_file():
                raise ValueError(f"quicksave file is missing or unsafe: {path.name}")
            identity = self.slot_identity(path)
            result = committed_save(path, *fingerprint, read_description=False)
            if self.slot_identity(path) != identity:
                raise ValueError(f"quicksave file changed during verification: {path.name}")
            return result

        for index, fingerprint in enumerate(originals, 1):
            backup = transaction / f"slot{index}.orig"
            snapshot = verify(backup, fingerprint)
            if snapshot is not None:
                expected.add(backup.name)
            archived = None
            if index < len(originals):
                archived = verify(saves / f"QuickSave{index + 1}.sav", fingerprint)
                if archived != snapshot:
                    raise ValueError("rotated quicksave differs from the original backup")
            verified.append({"backup": snapshot, "archived": archived})
        if ({path.name for path in transaction.iterdir()} != expected or
                any(path.is_symlink() or not path.is_file() for path in transaction.iterdir()) or
                (transaction / "committed").read_bytes() != b"complete\n"):
            raise ValueError("quicksave transaction contains incomplete or unexpected files")
        return {"transaction": receipt["transaction"], "previous_slots": verified}

    def latest_manual_checkpoint(self):
        excluded = ("autosave.sav", "turnsave.sav", "quicksave.sav")
        return max((item for item in self.save_transactions.values()
                    if item["status"] == "committed" and item["slot"].casefold() not in excluded),
                   default=None, key=lambda item: item["operation"])

    def export_checkpoint(self):
        checkpoint = self.latest_manual_checkpoint()
        if checkpoint is None:
            raise Unavailable("создайте штатное сохранение в доступном игровом контексте")
        path, observed = self.verify_save_transaction(checkpoint)
        target = Path("checkpoints") / str(checkpoint["operation"]) / path.name
        temporary = target.with_suffix(".tmp")
        try:
            copy_inputs(self.run, {path: temporary}, {path: observed["sha256"]})
            (self.run / temporary).replace(self.run / target)
        finally:
            (self.run / temporary).unlink(missing_ok=True)
        publish(self.run / target.with_suffix(".json"),
                json.dumps({"operation": checkpoint["operation"], **observed}, ensure_ascii=False) + "\n")
        return self.run / target

    def event(self, name, description=None, slot=None):
        if name == "SaveCompleted":
            return self.saved_event(description, slot)
        if name in ("SaveStarted", "SaveRejected", "SaveRestored", "SaveRecoveredPrior"):
            status = ("recovered-prior" if name == "SaveRecoveredPrior" else
                      name.removeprefix("Save").lower())
            for record in self.save_trace:
                token = (record["operation"], status)
                if (record["operation"] > self.save_floor and record["status"] == status and
                        token not in self.delivered_save_status and (slot is None or record["slot"] == slot)):
                    self.delivered_save_status.add(token)
                    return record.copy()
            return None
        if name == "QuestCompleted":
            recent = self.quest_state() - self.quest_floor - self.delivered_quests
            self.delivered_quests.update(recent)
            return {"quests": sorted(recent)} if recent else None
        latest = self.observed_events[name]
        if latest > max(self.event_floor[name], self.delivered_events[name]):
            self.delivered_events[name] = latest
            return {"generation": latest}
        return False

    def restore_checkpoint(self, expected=None):
        """Load the single staged slot using the original menu and console input."""
        self.wait(lambda: self.screen == SCREENS["MainMenu"], "main menu for checkpoint", 90_000)
        self.mark_events()
        for node, screen in (("Load", SCREENS["MainMenu"]), ("Slot0", SCREENS["LoadManager"]),
                             ("ButLoad", SCREENS["LoadManager"])):
            box = self.wait(lambda: self.screen == screen and self.control_box(node),
                            f"checkpoint control {node}", 90_000)
            x, y, w, h = box
            self.pad.touch = (x + w // 2, y + h // 2)
            self.pad.submit(timeout=30)
            time.sleep(0.1)
            self.pad.touch = None
            self.pad.submit(timeout=90)
        loaded_screens = (SCREENS["Hangar"], SCREENS["Planet"], SCREENS["StarSystem"],
                          SCREENS["Government"], SCREENS["Trade"])
        self.wait(lambda: self.observed_events["LoadCompleted"] > self.event_floor["LoadCompleted"]
                  and (self.screen in loaded_screens if expected is None else self.screen == expected["screen"]),
                  "restored checkpoint and presented screen", 90_000)
        if expected is not None and self.checkpoint != expected["state"]:
            raise ValueError("the restored checkpoint differs from the recorded game state")
        return {"screen": self.screen, "state": self.checkpoint.copy()}

    def capture(self, name, screen=None, timeout=8000):
        self.inspect()
        if screen is None and self.battle_active:
            self.capture_battle(name, timeout)
            return
        if screen is None:
            screen = self.screen
        if screen is None:
            raise RuntimeError("no completed game screen to capture")
        self.frame += 1
        internal = self.stage / "frames"
        publish(internal / "frame-request.txt", f"{self.frame} {screen}\n")
        metadata = internal / f"frame-{self.frame}.json"

        def read_metadata():
            try:
                return json.loads(metadata.read_text(encoding="utf-8"))
            except OSError as error:
                if error.errno == errno.ENOENT or sharing_collision(error):
                    return None
                raise

        data = self.wait(read_metadata, f"capture {name} on screen {screen}", timeout)
        if not data["complete"] or data["screen"] != screen:
            raise RuntimeError(f"capture {name} returned incomplete or unexpected frame")
        ppm_to_png(internal / f"frame-{self.frame}.ppm", self.run / "frames" / f"{name}.png",
                   (data["width"], data["height"]))
        data.update(build_id=self.manifest["build_id"], session=self.run.name,
                    focus=self.focus(), consumed_input=self.pad.consumed, renderer="native-rgb565")
        publish(self.run / "frames" / f"{name}.json", json.dumps(data) + "\n")

    def capture_battle(self, name, timeout):
        previous = set(self.stage.glob("map-frame-*.png"))
        publish(self.stage / "frame-request", "\n")

        def read_frame():
            if not self.battle_active:
                raise RuntimeError("MatrixGame ended during frame capture")
            for path in self.stage.glob("map-frame-*.png"):
                if path in previous:
                    continue
                try:
                    return path.read_bytes()
                except OSError as error:
                    if error.errno != errno.ENOENT and not sharing_collision(error):
                        raise
            return None

        png = self.wait(read_frame, f"capture {name} in MatrixGame", timeout)
        (self.run / "frames" / f"{name}.png").write_bytes(png)
        data = {"complete": True, "renderer": "native-d3d9", "build_id": self.manifest["build_id"],
                "session": self.run.name, "consumed_input": self.pad.consumed, "battle": self.battle_state}
        publish(self.run / "frames" / f"{name}.json", json.dumps(data) + "\n")


def failure_frame(session):
    if session.screen is not None and session.process.poll() is None:
        try:
            session.capture("failure", timeout=1500)
            return {"name": "failure", "fresh": True, "screen": session.screen}
        except (OSError, RuntimeError, ValueError):
            pass
    latest = sorted((session.run / "frames").glob("*.json"), key=lambda path: path.stat().st_mtime, reverse=True)
    for path in latest:
        if path.with_suffix(".png").is_file():
            saved = json.loads(path.read_text(encoding="utf-8"))
            return {"name": path.stem, "fresh": False, "screen": saved.get("screen"),
                    "current_screen": session.screen, "age_ms": round((time.time() - path.stat().st_mtime) * 1000)}
    return None


def checked_build(args, *, interactive=False):
    windows = getattr(args, "backend", None) == "windows"
    if sys.platform != ("win32" if windows else "linux"):
        raise Unavailable("Windows campaign requires native Windows; Linux campaign requires Linux/WSLg")
    build = args.host_build.resolve()
    binary = build / ("linked/rangers-hostview.exe" if windows else "original-game-host")
    if not binary.is_file() or not (build / "report.json").is_file():
        raise Unavailable(f"verified host binary and report required under {build}")
    build_report = json.loads((build / "report.json").read_text(encoding="utf-8"))
    if windows:
        from .windows import RUNTIME_LIBRARIES

        libraries = build_report.get("libraries", {})
        if (build_report.get("target") != "windows" or libraries.keys() != RUNTIME_LIBRARIES.keys()
                or any(not (binary.parent / name).is_file()
                       or digest(binary.parent / name) != checksum for name, checksum in libraries.items())):
            raise Unavailable("Windows build report or runtime DLLs are missing or have changed")
    binary_hash = digest(binary)
    if binary_hash != build_report.get("binary_sha256"):
        replay_check = getattr(args, "replay_check", None)
        if replay_check and replay_check.get("expected"):
            replay_check["differences"] = [{
                "field": "binary_sha256", "recorded": replay_check["expected"].get("binary_sha256"),
                "current": binary_hash,
            }]
            raise ValueError("the current binary does not match its own build report")
        raise Unavailable("host binary SHA-256 disagrees with its build report")
    revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
    header_matches = build_report.get("hostview_header_sha256") == {
        name: digest(ROOT / "port/switch/platform" / name)
        for name in ("hostview_sdl.hpp", "host_frame_capture.hpp")
    }
    if not args.allow_different_build:
        expected = build_report.get("compiled_dependencies_sha256") or build_report.get("compiled_sources_sha256", {})
        if revision != build_report.get("git_head") or not header_matches or not expected or any(
                not (ROOT / name).is_file() or digest(ROOT / name) != checksum
                for name, checksum in expected.items()):
            raise Unavailable("host build differs from the current revision or HostView sources; rebuild it")
    elif interactive and not build_report.get("hostview_header_sha256"):
        raise Unavailable("this historical host binary has no interactive HostView backend")
    return binary, build_report, binary_hash, revision, header_matches


@contextmanager
def campaign(args, run, *, interactive=False):
    windows = getattr(args, "backend", None) == "windows"
    windowed = getattr(args, "windowed", False)
    background = getattr(args, "background", False)
    if (windowed or background) and not windows:
        raise Unavailable("--windowed and --background require the Windows backend")
    uses_native_window = interactive or windowed or background
    game = args.game_root.resolve()
    if not (game / "CFG/Main.dat").is_file() or not (game / "DATA").is_dir():
        raise Unavailable(f"missing original CFG/Main.dat or DATA under {game}")
    if interactive and not windows:
        driver = os.environ.get("SDL_VIDEODRIVER")
        if ((driver == "x11" and not os.environ.get("DISPLAY")) or
                (driver == "wayland" and not os.environ.get("WAYLAND_DISPLAY")) or
                (not driver and not any(os.environ.get(key) for key in ("DISPLAY", "WAYLAND_DISPLAY")))):
            raise Unavailable("interactive HostView needs an SDL desktop display (X11 or Wayland)")
    binary, build_report, binary_hash, revision, header_matches = checked_build(args, interactive=interactive)
    if background and build_report.get("background_window") != BACKGROUND_WINDOW_POLICY:
        raise Unavailable("this Windows build lacks the hidden campaign window policy; rebuild before using --background")
    config = (args.config_root or game).resolve()
    files = {path: Path("user/config") / path.name for path in
             (config / name for name in ("CFG.TXT", "Lang.txt", "newgame.txt", "controller.ini",
                                         "controller.ini.bak", "QuestComplate.dat"))
             if path.is_file()}
    if quicksave_config := getattr(args, "quicksave_config", None):
        files.pop(config / "CFG.TXT", None)
        files[quicksave_config] = Path("user/config/CFG.TXT")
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
                "focus_screen_binding": build_report.get("hostview_protocol", 1) >= 2,
                "game_root": str(game),
                "backend": "windows-sdl2" if windows else "linux-sdl2" if interactive else "linux-headless"}
    replay_check = getattr(args, "replay_check", None)
    fps = getattr(args, "fps", None)
    shared_presenter = build_report.get("hostview_protocol", 1) >= 3
    uses_presenter = uses_native_window or (shared_presenter and (replay_check is not None or fps is not None))
    manifest["presentation"] = {
        "fps_limit": fps,
        "sink": ("sdl-hidden-window" if background else "sdl-window" if uses_native_window
                 else "sdl-dummy" if uses_presenter else "capture-only"),
        "cadence": "rgb565-sdl" if uses_presenter else None,
    }
    if replay_check is not None or getattr(args, "command", None) == "record" or getattr(args, "panel", False):
        manifest["replay_identity"] = replay_identity(
            binary, build_report, binary_hash, files, hashes, game, RUNS.parent / "resource-manifests",
            manifest["fixture_seed"], fps)
    publish(run / "manifest.json", json.dumps(manifest, ensure_ascii=False, indent=2) + "\n")
    if fps is not None and not uses_presenter:
        raise Unavailable("this host build cannot apply a presentation FPS limit in Headless")
    if replay_check is not None and replay_check["mode"] != "legacy" and not uses_presenter:
        raise Unavailable("this host build has no comparable Headless presentation backend")
    if replay_check is not None and replay_check["mode"] != "legacy":
        differences = replay_differences(replay_check["expected"], manifest["replay_identity"])
        replay_check["differences"] = differences
        allowed = BUILD_FIELDS if replay_check["mode"] == "cross-build" else ()
        if any(change["field"] not in allowed for change in differences):
            raise ValueError("recording preconditions differ; see replay differences in the report")
    with temporary_profile(run if windows else STAGING_ROOT) as stage, ExitStack() as stack:
        (stage / "frames").mkdir()
        copy_inputs(stage, files, hashes)
        if (getattr(args, "command", None) == "record" or getattr(args, "panel", False)) and (stage / "user").is_dir():
            shutil.copytree(stage / "user", run / "user-initial")
        env = runtime_env(binary, {name: value for name, value in os.environ.items()
                                   if not name.startswith(("E2E", "SRHD_HOSTVIEW_"))})
        env.update(E2E5_GAME_ROOT=str(game),
                   E2E515_FOCUS_SNAPSHOT=str(stage / "focus.txt"), E2E515_FOCUS_TRACE="1",
                   SRHD_HOSTVIEW_FRAMES=str(stage / "frames"), SRHD_HOSTVIEW_OSK="1",
                   SRHD_HOSTVIEW_SAVE_EVENTS="1",
                   SRHD_HOSTVIEW_FOCUS="1",
                   SRHD_HOSTVIEW_STOP=str(stage / "stop-game"))
        presentation_stats = stage / "presentation-stats.txt"
        if uses_presenter:
            env.update(SRHD_HOSTVIEW_PRESENTATION="1",
                       SRHD_HOSTVIEW_FPS_LIMIT=str(fps or 0),
                       SRHD_HOSTVIEW_PRESENTATION_STATS=str(presentation_stats))
        if not header_matches:
            env.update(E2E511_HOST_FRAMES=str(stage / "frames"), E2E515_HOST_FRAME_CAPTURE="1")
        if getattr(args, "observe_checkpoints", False):
            env["E2E515_SAVE_CHECKPOINTS"] = "1"
        if getattr(args, "observe_arcade", False) or getattr(args, "command", None) == "record":
            env["E2E515_ARCADE_TRACE"] = "1"
        if getattr(args, "observe_quests", False):
            env["E2E515_QUEST_TRACE"] = "1"
        if getattr(args, "observe_frames", False):
            env["SRHD_HOSTVIEW_FRAME_COUNTER"] = str(stage / "frame-counter.txt")
        if manifest["fixture_seed"] is not None:
            env["E2E511_HOST_GENERATION_SEED"] = str(manifest["fixture_seed"])
        if interactive:
            env["SRHD_HOSTVIEW_INTERACTIVE"] = "1"
            if getattr(args, "panel", False):
                env.update(SRHD_HOSTVIEW_STATUS=str(stage / "host-status.txt"),
                           SRHD_HOSTVIEW_RESET=str(stage / "reset-input"))
                if windows:
                    env["SRHD_HOSTVIEW_BATTLE_STATUS"] = str(stage)
            if getattr(args, "command", None) == "record":
                env["SRHD_HOSTVIEW_RECORD_RAW"] = str(stage / "input-recording.txt")
                if windows:
                    env["SRHD_HOSTVIEW_BATTLE_STATUS"] = str(stage)
                if getattr(args, "after_load", False):
                    env["SRHD_HOSTVIEW_RECORD_GATE"] = str(stage / "record-input")
            elif getattr(args, "panel", False):
                env.update(SRHD_HOSTVIEW_RECORD_RAW=str(stage / "input-recording.txt"),
                           SRHD_HOSTVIEW_RECORD_GATE=str(stage / "record-input"))
            for name in ("SDL_VIDEODRIVER", "SDL_AUDIODRIVER"):
                if env.get(name) == "dummy":
                    env.pop(name)
        else:
            env.update(SDL_VIDEODRIVER="windows" if uses_native_window else "dummy", SDL_AUDIODRIVER="dummy")
            if background:
                env["SRHD_HOSTVIEW_BACKGROUND"] = "1"
            if header_matches:
                env["SRHD_HOSTVIEW_MAILBOX"] = str(stage)
            else:
                env["E2E515_HOST_PAD_MAILBOX"] = "1"
        stdout, stderr = (stack.enter_context((run / "logs" / name).open("wb"))
                          for name in ("stdout.log", "stderr.log"))
        creation_flags = 0
        if windows:
            creation_flags = subprocess.BELOW_NORMAL_PRIORITY_CLASS | subprocess.CREATE_NEW_PROCESS_GROUP
            if background:
                creation_flags |= subprocess.CREATE_NO_WINDOW
        process = subprocess.Popen([str(binary)], cwd=stage, env=env, stdout=stdout, stderr=stderr,
                                   start_new_session=not windows, creationflags=creation_flags)
        session = Campaign(process, stage, run, manifest)
        try:
            yield session
        finally:
            session.stop(interactive=interactive, native_stop=header_matches)
            session.presentation = dict(manifest["presentation"], evidence="unavailable")
            if background:
                with (run / "logs/stderr.log").open("rb") as log:
                    session.presentation["hidden"] = any(
                        line.rstrip() == b"HOSTVIEW_BACKGROUND_WINDOW hidden=1 focused=0" for line in log)
            if presentation_stats.is_file():
                try:
                    limit, submitted, presented, elapsed, driver = presentation_stats.read_text(
                        encoding="ascii").split()
                    limit, submitted, presented, elapsed = map(int, (limit, submitted, presented, elapsed))
                    if not (0 <= presented <= submitted and limit in (0, 10, 15, 20, 30, 60) and elapsed >= 0):
                        raise ValueError("invalid native presentation counters")
                except (OSError, ValueError) as error:
                    session.presentation.update(evidence="invalid", error=str(error))
                else:
                    session.presentation.update(
                        evidence="measured", driver=driver, applied_limit=limit or None,
                        submitted_game_frames=submitted, presented_frames=presented,
                        present_interval_total_us=elapsed, simulation_rate="not measured",
                        measured_fps=round((presented - 1) * 1_000_000 / elapsed, 2)
                        if presented > 1 and elapsed else None)
            for path in (*session.logs[:2], session.focus_path, stage / "input-recording.txt",
                         stage / "input-recording.txt.limit"):
                if path.is_file():
                    shutil.copy2(path, run / "logs" / path.name)
            if windows:
                for path in stage.glob("map-frame-*.png"):
                    shutil.copy2(path, run / "frames" / path.name)
            if getattr(args, "after_load", False):
                for suffix in ("", ".limit"):
                    raw = stage / f"input-recording.txt.1{suffix}"
                    if raw.is_file():
                        shutil.copy2(raw, run / "logs" / f"input-recording.txt{suffix}")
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
    evidence = None
    if op in ("press", "down", "hold", "sample", "stick", "touch", "swipe", "touch_control", "touch_quest_answer",
              "touch_battle_target") and not session.events_pinned:
        session.mark_events()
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
        pad.submit(timeout=fields.get("timeout_ms", session.sample_ack_ms) / 1000)
    elif op in ("touch", "swipe", "touch_control", "touch_battle_target", "touch_quest_answer"):
        if op == "touch_battle_target":
            last_point, stable_since = None, 0
            stable_frames = fields.get("stable_frames", 0)

            def observed_target():
                nonlocal last_point, stable_since
                state = session.battle_after_input()
                point = state.get("targets", {}).get(fields["target"])
                if not point or min(point) < 0:
                    last_point = None
                    return None
                frames = state["frames"]
                if last_point != point:
                    last_point = point
                    stable_since = frames
                return point if frames - stable_since >= stable_frames else None

            x, y = session.wait(observed_target, f"MatrixGame target {fields['target']}", timeout)
            evidence = {"target": fields["target"], "position": [x, y]}
        elif op == "touch_control":
            name = fields["name"]
            box = session.wait(lambda: session.control_box(name), f"native control {name}", timeout)
            left, top, width, height = box
            x, y = left + width // 2, top + height // 2
            evidence = {"control": name, "position": [x, y]}
        elif op == "touch_quest_answer":
            def observed_answer():
                current = session.visible_quest_answers()
                if current is None:
                    return None
                if "prefix" in fields:
                    prefixes = (fields["prefix"].strip().casefold(),)
                else:
                    page = " ".join(current[0].casefold().split())
                    prefixes = tuple(prefix.strip().casefold() for fragment, prefix in fields["choices"].items()
                                     if " ".join(fragment.casefold().split()) in page)
                matches = [(label, box) for label, box in current[1] if label.casefold().startswith(prefixes)]
                if len(matches) > 1:
                    raise AssertionError(f"ambiguous visible quest answers for {prefixes!r}")
                return (current, matches[0]) if matches else None

            before, (label, (left, top, width, height)) = session.wait(observed_answer, "visible quest answer", timeout)
            x, y = left + width // 2, top + height // 2
            evidence = {"answer": label, "position": [x, y]}
        else:
            x, y = fields["x"], fields["y"]
        pad.touch = (x, y)
        pad.submit(timeout=timeout / 1000)
        if op == "swipe":
            count = min(40, max(1, ms // 30))
            started = time.monotonic()
            for tick in range(1, count + 1):
                fraction = tick / count
                time.sleep(max(0, started + (ms / 1000) * fraction - time.monotonic()))
                pad.touch = (round(x + (fields["to_x"] - x) * fraction),
                             round(y + (fields["to_y"] - y) * fraction))
                pad.submit(timeout=timeout / 1000)
        else:
            time.sleep(ms / 1000)
        pad.touch = None
        pad.submit(timeout=timeout / 1000)
        if op == "touch_quest_answer":
            def quest_advanced():
                if session.screen != SCREENS["TextQuest"]:
                    return True
                after = session.visible_quest_answers()
                return after is not None and (after[0], [label for label, _ in after[1]]) != (
                    before[0], [label for label, _ in before[1]])

            session.wait(quest_advanced, "quest page advances", timeout)
    elif op == "wait":
        time.sleep(ms / 1000)
    elif op == "restore_checkpoint":
        if not any(path.suffix.casefold() == ".sav" and path.is_file()
                   for path in (session.stage / "user/config/save").glob("*")):
            raise ValueError("restore_checkpoint requires a staged save")
        evidence = session.restore_checkpoint()
    elif op == "wait_battle":
        name, expected = fields["field"], fields["equals"]
        def observed_battle():
            state = session.battle_after_input()
            return state if state.get(name) == expected else None

        observed = session.wait(observed_battle, f"MatrixGame {name} = {expected}", timeout)
        evidence = {"battle": {name: expected}, "battle_input_sequence": observed["input_sequence"]}
    elif op == "wait_arcade":
        name, expected = fields["field"], fields["equals"]

        def observed_arcade():
            state = session.visible_arcade_state()
            return state if state.get(name) == expected else None

        observed = session.wait(observed_arcade, f"arcade {name} = {expected}", timeout)
        evidence = {"arcade": observed}
    elif op == "wait_government_battle":
        completion = fields["completion"]
        generation = session.observed_events["BattleEntered"]

        def result_for_current_battle():
            observed = session.government_battle
            return observed if observed and generation > 0 and observed["battle"] == generation else None

        observed = session.wait(result_for_current_battle, "government battle history", timeout)
        if (observed["completion"] != completion or observed["history_completion"] != completion or
                observed["history_after"] != observed["history_before"] + 1 or not observed["statistics_match"]):
            raise AssertionError(f"government battle history differs from result {completion}: {observed}")
        evidence = {"government_battle": observed}
    elif op == "wait_frames":
        battle_generation = session.observed_events["BattleEntered"] if session.battle_active else None

        def observable_count():
            if battle_generation is not None and (not session.battle_active or
                    session.observed_events["BattleEntered"] != battle_generation):
                raise RuntimeError("MatrixGame ended during frame wait")
            count = session.frame_count()
            return None if count is None else (count,)

        initial, = session.wait(observable_count, "frame counter baseline", timeout)
        session.wait(lambda: (count := observable_count()) is not None
                     and count[0] >= initial + fields["count"], f"{fields['count']} new completed frames", timeout)
    elif op in ("wait_screen", "assert_screen"):
        expected = fields["screen"]
        if op == "wait_screen":
            session.wait(lambda: session.screen == expected, f"screen {expected}", timeout)
        elif session.screen != expected:
            raise AssertionError(f"screen {session.screen}, expected {expected}")
        evidence = {"screen": session.screen}
    elif op in ("wait_focus", "assert_focus"):
        expected = fields["name"]
        if op == "wait_focus":
            session.wait(lambda: session.focus() == expected, f"focus {expected}", timeout)
        elif session.focus() != expected:
            raise AssertionError(f"focus {session.focus()!r}, expected {expected!r}")
        evidence = {"screen": session.screen, "focus": session.focus()}
    elif op == "shot":
        session.capture(fields["name"], fields.get("screen"), timeout)
        result["frames"].append(fields["name"])
    elif op in ("text", "cancel_text"):
        session.wait(lambda: session.osk() is not None, "game keyboard request", timeout)
        session.respond_to_osk(session.osk(), fields.get("value"))
    elif op in ("assert_checkpoint", "wait_checkpoint"):
        if op == "wait_checkpoint":
            session.wait(lambda: (session.checkpoint or {}).get(fields["field"]) == fields["equals"],
                         f"checkpoint {fields['field']} = {fields['equals']}", timeout)
        value = (session.checkpoint or {}).get(fields["field"])
        if value != fields["equals"]:
            raise AssertionError(f"checkpoint {fields['field']}: {value!r} != {fields['equals']!r}")
        evidence = {"checkpoint": {fields["field"]: value}}
    elif op == "wait_save":
        evidence = session.wait(lambda: session.saved_event(fields["description"]),
                                f"save publication {fields['description']}", timeout)
        session.events_pinned = False
    elif op == "wait_event":
        name = fields["event"]
        evidence = session.wait(lambda: session.event(name, fields.get("description"), fields.get("slot")), name, timeout)
        if name != "SaveStarted":
            session.events_pinned = False
    elif op == "mark_events":
        session.mark_events()
        session.events_pinned = True
    elif op == "assert_save_exists":
        saved = session.find_save(fields["description"])
        if not saved:
            raise AssertionError(f"save with description {fields['description']!r} is missing")
        evidence = {"slot": saved.name}
    session.inspect()
    if session.process.poll() is not None:
        raise RuntimeError(f"game exited {session.process.returncode} during {op}")
    return evidence


def run_scenario(args, run, steps):
    session_start = time.monotonic()
    result = {"status": "RUNNING", "steps": [], "frames": [], "last_successful_step": 0}
    verification = {"input_samples_accepted": 0, "observed_game_checks": 0}
    result["verification"] = verification
    if getattr(args, "replay_check", None) is not None:
        result["replay"] = {key: value for key, value in args.replay_check.items() if key != "expected"}
    timing = {"samples": 0, "max_lateness_ms": 0, "outside_tolerance": 0,
              "tolerance_ms": getattr(args, "max_lateness_ms", 100)}
    if any("at_ms" in step.fields for step in steps):
        result["timing"] = timing
    extended = len(steps) > 500
    if extended:
        result["step_log"] = "logs/steps.jsonl"
    restore = (getattr(args, "replay_check", None) or {}).get("restore_checkpoint")
    args.observe_checkpoints = restore is not None or any(
        step.op in ("assert_checkpoint", "wait_checkpoint", "restore_checkpoint") or step.fields.get("event") == "LoadCompleted"
        for step in steps)
    args.observe_frames = any(step.op == "wait_frames" for step in steps)
    args.observe_arcade = any(step.op == "wait_arcade" for step in steps)
    args.observe_quests = any(step.op == "touch_quest_answer" for step in steps)
    report(run, result)
    session = None
    try:
        with ExitStack() as stack:
            session = stack.enter_context(campaign(args, run))
            result["pid"] = getattr(session.process, "pid", None)
            session.sample_ack_ms = getattr(args, "ack_timeout_ms", session.sample_ack_ms)
            if restore:
                session.restore_checkpoint(restore)
                result["checkpoint_verified"] = {"screen": session.screen, "state": session.checkpoint}
            trace = stack.enter_context((run / result["step_log"]).open("w", encoding="utf-8", buffering=1)) if extended else None
            playback_start = None
            for index, step in enumerate(steps, 1):
                scheduled = None
                if "at_ms" in step.fields:
                    if playback_start is None:
                        session.wait(lambda: session.screen is not None, "first playable frame", 90_000)
                        expected_screen = (getattr(args, "replay_check", None) or {}).get("initial_screen")
                        if expected_screen is not None and session.screen != expected_screen:
                            raise ValueError(f"initial replay screen {session.screen} differs from {expected_screen}")
                        playback_start = time.monotonic()
                    scheduled = playback_start + step.fields["at_ms"] / 1000
                    time.sleep(max(0, scheduled - time.monotonic()))
                started = time.monotonic()
                before_input = session.pad.consumed
                entry = {"index": index, "op": step.op, "fields": step.fields, "status": "RUNNING"}
                result["steps"].append(entry)
                if extended and len(result["steps"]) > 160:
                    del result["steps"][0]
                try:
                    evidence = execute(session, step, result)
                    if evidence is not None:
                        entry["game_evidence"] = evidence
                        verification["observed_game_checks"] += 1
                    entry["status"] = "PASS"
                    result["last_successful_step"] = index
                except (Exception, KeyboardInterrupt) as error:
                    entry.update(status="CANCELLED" if isinstance(error, KeyboardInterrupt) else "FAIL",
                                 error=str(error) or type(error).__name__)
                    try:
                        frame = failure_frame(session)
                        if frame:
                            result["failure_frame"] = frame
                            if frame["name"] not in result["frames"]:
                                result["frames"].append(frame["name"])
                    except (OSError, RuntimeError, ValueError):
                        pass
                    raise
                finally:
                    accepted = (session.pad.consumed or 0) - (before_input or 0)
                    if accepted > 0:
                        verification["input_samples_accepted"] += accepted
                    submitted = session.osk_submitted_at if step.op in ("text", "cancel_text") else session.pad.submitted_at
                    if scheduled is not None and submitted is not None and submitted >= started:
                        lateness = max(0, round((submitted - scheduled) * 1000))
                        entry["replay_lateness_ms"] = lateness
                        timing["samples"] += 1
                        timing["max_lateness_ms"] = max(timing["max_lateness_ms"], lateness)
                        if lateness > timing["tolerance_ms"]:
                            timing["outside_tolerance"] += 1
                    entry.update(elapsed_ms=round((time.monotonic() - started) * 1000),
                                 input_sent=session.pad.sent, input_consumed=session.pad.consumed,
                                 screen=session.screen, focus=session.focus(),
                                 checkpoint=session.checkpoint)
                    if trace:
                        trace.write(json.dumps(entry, ensure_ascii=False) + "\n")
                    if not extended or index % 128 == 0:
                        report(run, result)
            if playback_start is not None:
                duration = (getattr(args, "replay_check", None) or {}).get("duration_ms")
                if duration is not None:
                    until = playback_start + duration / 1000
                    while time.monotonic() < until:
                        session.inspect()
                        if session.process.poll() is not None:
                            raise RuntimeError("game exited before the recorded input ended")
                        time.sleep(max(0, min(0.02, until - time.monotonic())))
            session.inspect()
            result["final_screen"] = session.screen
        result.update(status="PASS", shutdown=session.shutdown, original_inputs_unchanged=True)
        if timing["outside_tolerance"]:
            result.update(status="FAIL", error="recorded input exceeded the replay timing tolerance")
    except Unavailable as error:
        result.update(status="BLOCKED", error=str(error))
    except KeyboardInterrupt:
        result.update(status="CANCELLED", error="scenario interrupted by the user")
    except Exception as error:
        result.update(status="FAIL", error=str(error) or type(error).__name__)
    if session is not None and session.save_trace:
        result["save_transactions"] = session.save_trace
    if session is not None:
        result["presentation"] = getattr(session, "presentation", {})
        if result["status"] == "PASS" and session.manifest["presentation"]["cadence"]:
            measurement = result["presentation"]
            if (measurement.get("evidence") != "measured" or
                    measurement.get("applied_limit") != getattr(args, "fps", None) or
                    not measurement.get("presented_frames")):
                result.update(status="FAIL", error="presentation FPS limit was not confirmed by the renderer")
            if getattr(args, "background", False) and measurement.get("hidden") is not True:
                result.update(status="FAIL", error="native Windows window did not confirm hidden presentation")
    result["elapsed_ms"] = round((time.monotonic() - session_start) * 1000)
    if "replay" in result:
        result["replay"]["differences"] = args.replay_check.get("differences", [])
    report(run, result)
    return result
