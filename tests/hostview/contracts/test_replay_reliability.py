import json
import errno
import os
from contextlib import contextmanager
from pathlib import Path
import sys
from subprocess import Popen
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools"))

from hostview import scenario
from hostview.provenance import digest, resource_identity
from hostview.replay import EVENT_LIMIT, recording
from hostview.session import Campaign, campaign, focus_graph, run_scenario


class ReplayReliability(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.game = self.root / "game"
        (self.game / "CFG").mkdir(parents=True)
        (self.game / "DATA").mkdir()
        (self.game / "CFG/Main.dat").write_bytes(b"fixture")
        self.config = self.root / "config"
        self.config.mkdir()
        (self.config / "CFG.TXT").write_text("settings")
        self.slot = self.config / "slot.sav"
        self.slot.write_bytes(b"slot")
        self.binary = self.root / "original-game-host"
        self.binary.write_bytes(b"compiled")
        self.args = SimpleNamespace(game_root=self.game, config_root=self.config,
                                    save=self.slot, fps=30, seed=7, command="record")
        self.native = {"build_id": "first", "compiled_sources_sha256": {"main.cpp": "test"}}
        self.process = SimpleNamespace(poll=lambda: 0, returncode=0)
        self.popen = self.start_patch("hostview.session.subprocess.Popen", return_value=self.process)
        self.start_patch("hostview.session.RUNS", self.root / "runs")
        self.start_patch("hostview.session.STAGING_ROOT", self.root)
        self.start_patch("hostview.provenance.library_identity", return_value={"libokgf.so": "okgf"})
        self.start_patch("hostview.session.checked_build", side_effect=lambda *a, **k: (
            self.binary, self.native, digest(self.binary), "current", True))
        capture = self.output("record")
        with campaign(self.args, capture) as session:
            self.recorded = session.manifest["replay_identity"]
        self.popen.reset_mock()
        self.args.command = "replay"

    def start_patch(self, name, *args, **kwargs):
        context = patch(name, *args, **kwargs)
        self.addCleanup(context.stop)
        return context.start()

    def output(self, name):
        directory = self.root / "runs" / name
        (directory / "logs").mkdir(parents=True)
        return directory

    def play(self, mode="strict"):
        self.args.replay_check = {"expected": self.recorded, "mode": mode}
        return run_scenario(self.args, self.output(mode), [])

    def test_strict_matching_conditions_spawn(self):
        result = self.play()
        self.assertEqual(result["status"], "PASS")
        self.assertEqual(result["replay"]["differences"], [])
        self.popen.assert_called_once()

    def test_strict_different_binary_stops_before_spawn(self):
        self.binary.write_bytes(b"different")
        result = self.play()
        self.assertEqual(result["status"], "FAIL")
        self.assertEqual([x["field"] for x in result["replay"]["differences"]], ["binary_sha256"])
        self.popen.assert_not_called()

    def test_strict_reports_save_and_configuration_changes(self):
        self.slot.write_bytes(b"other save")
        (self.config / "CFG.TXT").write_text("other settings")
        result = self.play()
        self.assertEqual(result["status"], "FAIL")
        self.assertEqual({x["field"] for x in result["replay"]["differences"]},
                         {"configuration", "language", "save"})
        self.popen.assert_not_called()

    def test_explicit_cross_build_reports_differences(self):
        self.binary.write_bytes(b"different")
        self.native["compiled_sources_sha256"]["main.cpp"] = "modified"
        result = self.play("cross-build")
        self.assertEqual(result["status"], "PASS")
        self.assertEqual({x["field"] for x in result["replay"]["differences"]},
                         {"binary_sha256", "effective_sources_sha256"})
        self.popen.assert_called_once()

    def test_resource_change_with_restored_mtime(self):
        cache = self.root / "manifests"
        path = self.game / "DATA/pack"
        path.write_bytes(b"a")
        first = resource_identity(self.game, cache)
        before = path.stat()
        path.write_bytes(b"b")
        os.utime(path, ns=(before.st_atime_ns, before.st_mtime_ns))
        if path.stat().st_ctime_ns == before.st_ctime_ns:
            self.skipTest("filesystem does not expose a change timestamp")
        self.assertNotEqual(first, resource_identity(self.game, cache))

    def test_long_recording_preserves_order_and_last_state(self):
        raw = self.root / "samples.txt"
        with raw.open("w", encoding="ascii") as output:
            for index in range(100_000):
                output.write(f"{index * 2} {65536 if index % 2 else 1} -17 204 90 -44 20 30\n")
        keys = self.root / "osk.jsonl"
        keys.write_text('{"at": 1, "value": "Ёж"}\n', encoding="utf-8")
        recorded = recording(raw, keys, end_at_ms=200_150)
        path = self.root / "recording.json"
        path.write_text(json.dumps(recorded), encoding="utf-8")
        steps = scenario.read(path)
        self.assertEqual(len(steps), 100_001)
        self.assertEqual([step.op for step in steps[:3]], ["sample", "text", "sample"])
        self.assertEqual(steps[1].fields["value"], "Ёж")
        self.assertEqual(steps[-1].fields, {"at_ms": 199_998, "buttons": ["ZR"], "left": [-17, 204],
                                          "right": [90, -44], "touch": [20, 30]})
        self.assertFalse(recorded["truncated"])
        self.assertEqual(recorded["duration_ms"], 200_150)

    def test_recording_limit_keeps_the_prefix(self):
        raw = self.root / "samples.txt"
        raw.write_text("0 1 0 0 0 0 -1 -1\n" * (EVENT_LIMIT + 1), encoding="ascii")
        data = recording(raw)
        self.assertTrue(data["truncated"])
        self.assertEqual(sum(map(len, data["blocks"])), EVENT_LIMIT)

    def test_keyboard_order_within_the_same_millisecond(self):
        raw = self.root / "samples.txt"
        press = b"12 1 0 0 0 0 -1 -1\n"
        raw.write_bytes(press + b"12 0 0 0 0 0 -1 -1\n")
        keys = self.root / "osk.jsonl"
        keys.write_text(json.dumps({"at": 12, "value": "A", "raw_offset": len(press)}) + "\n")
        steps = recording(raw, keys)["blocks"][0]
        self.assertEqual([step["op"] for step in steps], ["sample", "text", "sample"])

    def test_save_uses_native_commit_and_detects_damage(self):
        run = self.output("save")
        stage = self.root / "stage"
        slots = stage / "user/config/save"
        slots.mkdir(parents=True)
        path = slots / "test.sav"
        payload = "\0".join(("RSG64", "v168", "Имя", "", "", "", "", "EZ", "")).encode("utf-16-le")
        payload += b"fixture state already verified by the native transaction"
        descriptor = f"{path.name.encode().hex()}|{len(payload)}|{zlib.crc32(payload):08x}"
        host = Campaign(self.process, stage, run, {})
        path.write_bytes(payload)
        host.observe_save(f"SRHD_HOSTVIEW_SAVE|1|started|{descriptor}")
        self.assertIsNone(host.event("SaveCompleted", "Имя"))
        host.observe_save(f"SRHD_HOSTVIEW_SAVE|1|restored|{descriptor}")
        self.assertIsNone(host.event("SaveCompleted", "Имя"))
        self.assertIsNone(host.latest_manual_checkpoint())
        host.observe_save(f"SRHD_HOSTVIEW_SAVE|2|started|{descriptor}")
        host.observe_save(f"SRHD_HOSTVIEW_SAVE|2|committed|{descriptor}")
        path.write_bytes(payload[:-1] + b"X")
        with self.assertRaisesRegex(ValueError, "CRC32"):
            host.event("SaveCompleted", "Имя")
        path.write_bytes(payload)
        self.assertEqual(host.event("SaveCompleted", "Имя")["operation"], 2)
        exported = host.export_checkpoint()
        self.assertEqual(exported, run / "checkpoints/2/test.sav")
        self.assertEqual(exported.read_bytes(), payload)
        self.assertIsNone(host.event("SaveCompleted", "Имя"))
        host.mark_events()
        self.assertIsNone(host.event("SaveCompleted", "Имя"))

    def test_old_event_and_old_focus_are_rejected(self):
        host = Campaign(self.process, self.root / "stage", self.output("old"), {})
        host.observed_events["LoadCompleted"] = 4
        host.mark_events()
        self.assertFalse(host.event("LoadCompleted"))
        host.observed_events["LoadCompleted"] += 1
        self.assertEqual(host.event("LoadCompleted"), {"generation": 5})
        self.assertFalse(host.event("LoadCompleted"))
        snapshot = ("controller graph scope=7 selected=2 count=1 screen=23\n"
                    "controller node scope=7 id=2 box=1,2,3,4 name=Exit\n"
                    "controller graph ready scope=7\n")
        self.assertEqual(focus_graph(snapshot, 4), (0, 0, []))
        self.assertEqual(focus_graph(snapshot, 23)[1], 2)

    def test_interrupted_replay_is_cancelled(self):
        self.popen.side_effect = KeyboardInterrupt
        result = self.play()
        self.assertEqual(result["status"], "CANCELLED")

    def test_interrupted_replay_joins_a_live_process(self):
        run = self.output("live-cancel")
        stage = self.root / "isolated"
        stage.mkdir()
        process = Popen([sys.executable, "-c", "import time; time.sleep(60)"])

        def cleanup():
            if process.poll() is None:
                process.kill()
                process.wait(timeout=5)

        self.addCleanup(cleanup)
        host = Campaign(process, stage, run, {})
        host.logs = ()

        @contextmanager
        def fixture(*args):
            try:
                yield host
            finally:
                host.stop(interactive=True, native_stop=False)

        with patch("hostview.session.campaign", fixture), patch("hostview.session.execute", side_effect=KeyboardInterrupt):
            result = run_scenario(self.args, run, [scenario.Step("press", {"buttons": ["A"]})])
        self.assertEqual(result["status"], "CANCELLED")
        self.assertIsNotNone(process.poll())

    def test_temporary_log_read_error_keeps_event_cursor(self):
        host = Campaign(self.process, self.root / "stage", self.output("log"), {})
        stderr = host.logs[2]
        stderr.write_text('E2E515_CHECKPOINT|{"phase":"load"}\n')
        original_open = Path.open

        def unavailable(path, *args, **kwargs):
            if path == stderr:
                raise OSError(errno.ENODATA, "transient log visibility")
            return original_open(path, *args, **kwargs)

        with patch.object(Path, "open", unavailable):
            host.inspect()
        self.assertEqual(host.observed_events["LoadCompleted"], 0)
        host.inspect()
        host.inspect()
        self.assertEqual(host.observed_events["LoadCompleted"], 1)

    def test_ack_timeout_retains_command_and_older_frame(self):
        run = self.output("timeout")
        (run / "frames").mkdir()
        (run / "frames/last.png").write_bytes(b"fixture")
        (run / "frames/last.json").write_text('{"screen": 1}')
        stage = self.root / "no-response"
        stage.mkdir()
        process = SimpleNamespace(poll=lambda: None)
        host = Campaign(process, stage, run, {})
        host.logs = ()
        host.screen = 4
        host.capture = lambda *a, **k: (_ for _ in ()).throw(TimeoutError("no fresh frame"))

        @contextmanager
        def fake_campaign(*args):
            yield host

        with patch("hostview.session.campaign", fake_campaign):
            result = run_scenario(self.args, run, [scenario.Step("press", {"buttons": ["A"], "timeout_ms": 20})])
        self.assertEqual(result["status"], "FAIL")
        self.assertIn("raw input not consumed", result["error"])
        self.assertEqual(result["steps"][-1]["input_sent"]["buttons"], ["A"])
        self.assertIsNone(result["steps"][-1]["input_consumed"])
        self.assertEqual(result["failure_frame"]["name"], "last")
        self.assertFalse(result["failure_frame"]["fresh"])
        self.assertEqual(result["failure_frame"]["screen"], 1)
