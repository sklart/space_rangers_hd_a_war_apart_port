import json
import errno
import struct
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch
import zlib

from PIL import Image

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools"))

from hostview import scenario
from hostview.assertions import completed_quests
from hostview.capture import ppm_to_png
from hostview.input import Pad, publish, wait_ack
from hostview.replay import recording
from hostview.reporting import report
from hostview.session import Campaign, Unavailable, checked_build, copy_inputs, digest, focus_graph, verify_inputs
from hostview.visual import compare
from hostview.windows import RUNTIME_LIBRARIES


class ActiveProcess:
    def poll(self):
        return None


class HostViewContracts(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)

    def test_windows_campaign_rejects_replaced_runtime_library(self):
        linked = self.root / "linked"
        linked.mkdir()
        binary = linked / "rangers-hostview.exe"
        binary.write_bytes(b"windows-executable")
        for name in RUNTIME_LIBRARIES:
            (linked / name).write_bytes(name.encode("ascii"))
        build_report = {"target": "windows", "binary_sha256": digest(binary),
                        "libraries": {name: digest(linked / name) for name in RUNTIME_LIBRARIES}}
        publish(self.root / "report.json", json.dumps(build_report))
        (linked / "SDL2.dll").write_bytes(b"changed")
        args = SimpleNamespace(backend="windows", host_build=self.root)
        with patch("hostview.session.sys.platform", "win32"), self.assertRaisesRegex(Unavailable, "runtime DLLs"):
            checked_build(args)

    def test_windows_capture_retries_during_metadata_publication(self):
        stage, run = self.root / "stage", self.root / "run"
        for directory in (stage, run):
            (directory / "frames").mkdir(parents=True)
        metadata = stage / "frames/frame-1.json"
        publish(metadata, json.dumps({"complete": True, "screen": 1, "width": 1, "height": 1}))
        (stage / "frames/frame-1.ppm").write_bytes(b"P6\n1 1\n255\n\xff\x00\x00")
        host = Campaign(ActiveProcess(), stage, run, {"build_id": "test", "backend": "windows-sdl2"})
        read = Path.read_text
        denied = False

        def read_during_publication(path, *args, **kwargs):
            nonlocal denied
            if path == metadata and not denied:
                denied = True
                raise PermissionError(errno.EACCES, "destination is being replaced")
            return read(path, *args, **kwargs)

        with patch("hostview.session.sys.platform", "win32"), patch.object(Path, "read_text", read_during_publication):
            host.capture("menu", screen=1, timeout=1000)
        self.assertTrue(denied)
        self.assertTrue((run / "frames/menu.png").is_file())

    def test_scenario_rejects_bad_input_and_paths(self):
        path = self.root / "scenario.json"
        for invalid in (
            {"op": "stick", "side": "right", "x": 2, "y": 0},
            {"op": "touch", "x": 1280, "y": 0},
            {"op": "press", "buttons": ["A", "A"]},
            {"op": "shot", "name": "../game"},
            {"op": "press", "buttons": ["F5"]},
            {"op": "wait", "ms": True},
        ):
            with self.subTest(invalid=invalid):
                path.write_text(json.dumps({"version": 1, "steps": [invalid]}))
                with self.assertRaisesRegex(ValueError, "step 1"):
                    scenario.read(path)

    def test_ack_accepts_only_current_sequence_and_mask(self):
        ack = self.root / "pad-ack.txt"
        publish(ack, "1 65537\n")
        with self.assertRaises(TimeoutError):
            wait_ack(self.root, ActiveProcess(), 2, 0, .02)
        publish(ack, "2 65537\n")
        with self.assertRaises(TimeoutError):
            wait_ack(self.root, ActiveProcess(), 2, 0, .02)
        publish(ack, "2 0\n")
        wait_ack(self.root, ActiveProcess(), 2, 0, .02)

    def test_ack_retries_windows_sharing_collision(self):
        collision = PermissionError(errno.EACCES, "destination is being replaced")
        with patch("hostview.input.sys.platform", "win32"), patch.object(
            Path, "read_text", side_effect=[collision, "2 0\n"]
        ) as read:
            wait_ack(self.root, ActiveProcess(), 2, 0, .1)
        self.assertEqual(read.call_count, 2)

    def test_simultaneous_input_and_release(self):
        pad = Pad(self.root, ActiveProcess())
        pad.buttons = {"A", "ZR"}
        pad.left, pad.right, pad.touch = (4000, -6000), (12, 14), (3, 5)
        mask = 1 | 65536 | 32768 | (1 << 18) | 1024
        ack = self.root / "pad-ack.txt"
        publish(ack, f"1 {mask}\n")
        pad.submit()
        self.assertEqual((self.root / "pad-input.txt").read_text(),
                         f"1 {mask} 3 5 4000 -6000 12 14\n")
        publish(ack, "2 0\n")
        pad.reset()
        self.assertEqual((self.root / "pad-input.txt").read_text(), "2 0\n")
        self.assertEqual(pad.consumed, 2)

    def test_replay_preserves_durations_and_neutral_release(self):
        raw = self.root / "input.txt"
        raw.write_text("0 1 200 300 -900 15 1000 200\n135 0 0 0 0 0 -1 -1\n")
        path = self.root / "recording.json"
        path.write_text(json.dumps(recording(raw)))
        down, up = scenario.read(path)
        self.assertEqual(down.fields["buttons"], ["A"])
        self.assertEqual(down.fields["touch"], [1000, 200])
        self.assertEqual(up.fields["at_ms"], 135)
        self.assertEqual(up.fields["buttons"], [])
        self.assertIsNone(up.fields["touch"])

    def test_focus_requires_complete_graph(self):
        first = "controller graph scope=7 selected=2 count=1\n"
        first += "controller node scope=7 id=2 box=1,2,3,4 name=Exit\n"
        truncated = "controller graph scope=8 selected=1 count=2\n"
        self.assertEqual(focus_graph(first), (0, 0, []))
        self.assertEqual(focus_graph(first + "controller graph ready scope=7\n" + truncated),
                         (7, 2, [(2, (1, 2, 3, 4), "Exit")]))

    def test_frame_conversion_and_visual_masks(self):
        raw = self.root / "capture.ppm"
        raw.write_bytes(b"P6\n2 1\n255\n\xff\0\0\0\0\xff")
        png = self.root / "frame.png"
        ppm_to_png(raw, png, (2, 1))
        alternate, delta = self.root / "new.png", self.root / "difference.png"
        with Image.open(png) as image:
            self.assertEqual(image.getpixel((1, 0)), (0, 0, 255))
            image.putpixel((0, 0), (0, 0, 0))
            image.save(alternate)
        self.assertEqual(compare(png, png, delta)["changed_pixels"], 0)
        result = compare(png, alternate, delta)
        self.assertEqual((result["status"], result["bounds"], result["maximum"]),
                         ("FAIL", (0, 0, 1, 1), 255))
        self.assertEqual(compare(png, alternate, delta, masks=[(0, 0, 1, 1)])["status"], "PASS")
        raw.write_bytes(b"P6\n2 1\n255\n\xff\0")
        with self.assertRaisesRegex(ValueError, "incomplete"):
            ppm_to_png(raw, png, (2, 1))

    def test_failed_report_is_readable_without_a_server(self):
        report(self.root, {"status": "FAIL", "error": "<wrong screen>", "last_successful_step": 2})
        self.assertEqual(json.loads((self.root / "result.json").read_text())["status"], "FAIL")
        html = (self.root / "report.html").read_text(encoding="utf-8")
        self.assertIn("&lt;wrong screen&gt;", html)
        self.assertIn("logs/stderr.log", html)
        self.assertNotIn("https://", html)

    def test_published_cli_is_importable(self):
        completed = subprocess.run([sys.executable, str(ROOT / "tools/hostview.py"), "--help"],
                                   check=True, capture_output=True, text=True)
        self.assertIn("record", completed.stdout)

    def test_isolated_profile_copies_and_rechecks_original_hash(self):
        source = self.root / "source.sav"
        source.write_bytes(b"fixture")
        stage = self.root / "stage"
        slot = Path("user/config/save/slot.sav")
        hashes = {source: digest(source)}
        copy_inputs(stage, {source: slot}, hashes)
        (stage / slot).write_bytes(b"changed by game")
        verify_inputs(hashes)
        source.write_bytes(b"unexpected change")
        with self.assertRaisesRegex(RuntimeError, "original input changed"):
            verify_inputs(hashes)
        with self.assertRaisesRegex(ValueError, "escaped"):
            copy_inputs(stage, {source: Path("../source.sav")}, hashes)

    def test_bad_keyboard_request_does_not_leave_process_running(self):
        (self.root / "osk-request.txt").write_text("1 0 42\n")
        process = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(20)"])
        try:
            host = Campaign(process, self.root, self.root, {})
            with self.assertRaisesRegex(ValueError, "incomplete"):
                host.osk()
            host.stop(interactive=True, native_stop=False)
            self.assertIsNotNone(process.poll())
            self.assertEqual(host.shutdown, "runner-stop")
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=5)

    def test_quest_event_requires_valid_native_checksum(self):
        record = self.root / "QuestComplate.dat"
        data = struct.pack("<iiiii", 4, 0, 0, 0, 1)
        record.write_bytes(struct.pack("<I", zlib.crc32(data)) + data)
        self.assertEqual(completed_quests(record), [1])
        record.write_bytes(b"\0" * 4 + data)
        with self.assertRaisesRegex(ValueError, "invalid"):
            completed_quests(record)


if __name__ == "__main__":
    unittest.main()
