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
from hostview.battle import recorded_states, validate_replay_timing, verify_state_assertions
from hostview.provenance import digest, resource_identity
from hostview.replay import EVENT_LIMIT, recording
from hostview.session import Campaign, campaign, focus_graph, run_scenario


class BattleReplayAssertions(unittest.TestCase):
    def test_records_battle_context_changes_with_game_time(self):
        observations = recorded_states(
            'ready\nHOSTVIEW_BATTLE_STATE {"mode":3,"paused":true,"time":0}\n'
            'HOSTVIEW_BATTLE_STATE {"mode":3,"paused":true,"time":0,"frames":11}\n'
            'HOSTVIEW_BATTLE_STATE {"mode":0,"paused":false,"time":30}\n'
            'HOSTVIEW_BATTLE_STATE {"mode":1,"paused":false,"time":70,"fire_order":true}\n'
        )
        self.assertEqual(observations, [
            {"mode": 3, "paused": True, "game_time_ms": 0},
            {"mode": 0, "paused": False, "game_time_ms": 30},
            {"mode": 1, "paused": False, "fire_order": True, "game_time_ms": 70},
        ])

    def test_replay_duration_covers_final_sample(self):
        samples = [SimpleNamespace(op="sample", fields={"at_ms": 150})]
        validate_replay_timing({"duration_ms": 250}, samples)
        with self.assertRaisesRegex(ValueError, "duration"):
            validate_replay_timing({"duration_ms": 100}, samples)
        with self.assertRaisesRegex(ValueError, "timestamped"):
            validate_replay_timing({"duration_ms": 250}, [SimpleNamespace(op="touch", fields={})])

    def test_reuses_one_snapshot_for_related_fields_and_requires_observed_movement(self):
        state = {"mode": 1, "selected_robots": 1, "robot_y": 130, "weapon_heat": 0}
        moved = dict(state, robot_y=120)
        fired = dict(moved, weapon_heat=5)
        assertions = [{"field": "mode", "equals": 1}, {"field": "selected_robots", "equals": 1},
                      {"mark": True}, {"field": "robot_y", "changed": True, "minimum_delta": -10},
                      {"field": "weapon_heat", "changed": True}]
        verify_state_assertions([state, moved, fired], assertions)
        with self.assertRaisesRegex(ValueError, "robot_y"):
            verify_state_assertions([state, dict(fired, robot_y=135)], assertions)
        with self.assertRaisesRegex(ValueError, "weapon_heat"):
            verify_state_assertions([state, moved], assertions)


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
        self.native = {"build_id": "first", "hostview_protocol": 3,
                       "compiled_sources_sha256": {"main.cpp": "test"}}
        self.process = SimpleNamespace(poll=lambda: 0, returncode=0)
        self.popen = self.start_patch("hostview.session.subprocess.Popen", side_effect=self.launch)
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

    def launch(self, *args, **kwargs):
        env = kwargs["env"]
        if stats := env.get("SRHD_HOSTVIEW_PRESENTATION_STATS"):
            fps = env["SRHD_HOSTVIEW_FPS_LIMIT"]
            Path(stats).write_text(f"{fps} 4 2 34567 dummy\n", encoding="ascii")
        return self.process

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
        env = self.popen.call_args.kwargs["env"]
        self.assertEqual(env["SDL_VIDEODRIVER"], "dummy")
        self.assertEqual(env["SRHD_HOSTVIEW_FPS_LIMIT"], "30")
        self.assertEqual(result["presentation"]["evidence"], "measured")
        self.assertEqual(result["presentation"]["submitted_game_frames"], 4)
        self.assertEqual(result["presentation"]["presented_frames"], 2)

    def test_strict_rejects_build_without_headless_limiter(self):
        self.native["hostview_protocol"] = 2
        self.assertEqual(self.play()["status"], "BLOCKED")
        self.popen.assert_not_called()

    def test_strict_requires_native_presentation_evidence(self):
        self.popen.side_effect = lambda *a, **k: self.process
        self.assertEqual(self.play()["status"], "FAIL")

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

    def test_quicksave_checks_rotated_slots_and_preserved_backups(self):
        stage = self.root / "stage"
        slots = stage / "user/config/save"
        backup = slots / ".e2e4-quicksave-backups/txn-01"
        backup.mkdir(parents=True)
        (backup / "manifest").write_bytes(b"fixture manifest")
        (backup / "committed").write_bytes(b"complete\n")
        data = "\0".join(("RSG64", "v168", "Quick", "", "", "", "", "EZ", "")).encode("utf-16-le")
        old = b"previous save contents"
        (slots / "QuickSave.sav").write_bytes(data)
        (backup / "slot1.orig").write_bytes(old)
        archived = slots / "QuickSave2.sav"
        archived.write_bytes(old)
        host = Campaign(self.process, stage, self.output("rotation"), {})
        slot = "QuickSave.sav"
        fields = f"{slot.encode().hex()}|{len(data)}|{zlib.crc32(data):08x}"
        host.observe_save(f"SRHD_HOSTVIEW_SAVE|1|started|{fields}")
        host.observe_save(f"SRHD_HOSTVIEW_SAVE|1|recovered-prior|{fields}")
        self.assertEqual(host.event("SaveRecoveredPrior", slot=slot)["operation"], 1)
        self.assertIsNone(host.event("SaveRestored", slot=slot))
        host.observe_save(f"SRHD_HOSTVIEW_SAVE|1|committed|{fields}|txn-01|{len(old)}:{zlib.crc32(old):x},-,-")
        (backup / "partial.tmp").touch()
        with self.assertRaisesRegex(ValueError, "incomplete"):
            host.event("SaveCompleted", slot=slot)
        (backup / "partial.tmp").unlink()
        for path in (archived, backup / "slot1.orig"):
            path.write_bytes(b"!" + old[1:])
            with self.assertRaisesRegex(ValueError, "CRC32"):
                host.event("SaveCompleted", slot=slot)
            path.write_bytes(old)
        proof = host.event("SaveCompleted", slot=slot)
        self.assertEqual(proof["operation"], 1)
        self.assertEqual(proof["rotation"]["previous_slots"][0]["archived"]["sha256"], digest(archived))
        self.assertIsNone(host.event("SaveCompleted", slot=slot))
        for operation, status, event in ((2, "rejected", "SaveRejected"), (3, "restored", "SaveRestored")):
            host.observe_save(f"SRHD_HOSTVIEW_SAVE|{operation}|started|{fields}")
            host.observe_save(f"SRHD_HOSTVIEW_SAVE|{operation}|{status}|{fields}")
            self.assertEqual(host.event(event, slot=slot)["operation"], operation)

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
