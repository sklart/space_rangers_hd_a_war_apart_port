import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import switch_battle_report as report


BUILD_ID = "a" * 40
REFERENCE = "benchmark-reference"
RELEASE = "release"


def frame_line(frame_count, elapsed):
    numbers = {key: 100 for key in report.GPU_KEYS}
    numbers.update(frames=frame_count, window_ms=elapsed, draws=frame_count * 30)
    return report.GPU_PREFIX + " ".join(f"{key}={value}" for key, value in numbers.items())


def battle(mask, frames, *, end=report.BATTLE_END, applied_mask=None):
    actual = mask if applied_mask is None else applied_mask
    return [
        report.BATTLE_START,
        f"[MATRIX_OPT] battle_mask={actual} requested_battle_mask={mask}",
        *(frame_line(*pair) for pair in frames),
        end,
    ]


def boot(profile, run_id, mask, *battles, build_id=BUILD_ID):
    lines = [
        f"[APPLICATION] level=Info version=1.0 git={'b' * 40} dirty=0 build_id={build_id}"
        f" run_id={run_id} profile=benchmark renderer_profile={profile} logs=sdmc:/test",
        f"[MATRIX_OPT] requested_battle_mask={mask}",
    ]
    return "\n".join(lines + [line for current in battles for line in current]) + "\n"


class SwitchBattleReportTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.manifest = self.root / "manifest.json"
        self.manifest.write_text(json.dumps({
            "profile": "benchmark", "build_id": BUILD_ID, "nro_sha256": "c" * 64,
        }), encoding="utf-8")
        self.log = self.root / "stderr.log"
        self.reference = boot(REFERENCE, "1-1", 33554303, battle(33554303, [(100, 5000), (50, 10000)]))
        self.release = boot(RELEASE, "2-2", 9007199254740863,
                            battle(9007199254740863, [(120, 5000), (60, 10000)]))

    def compare(self, *, number=1, windows=None, selected=(None, None)):
        return report.compare(self.manifest, [self.log, self.log], "same save and camera",
                              number, windows, selected)

    def test_reads_both_profiles_in_one_appended_log(self):
        self.log.write_text(self.reference + self.release, encoding="utf-8")
        result = self.compare()
        self.assertEqual(result["profiles"][REFERENCE]["aggregate_fps"], 10)
        self.assertEqual(result["profiles"][REFERENCE]["median_window_fps"], 12.5)
        self.assertEqual(result["profiles"][RELEASE]["aggregate_fps"], 12)
        self.assertEqual(result["profiles"][RELEASE]["per_frame"]["draws"], 30)
        self.assertAlmostEqual(result["aggregate_fps_change_percent"], 20)
        self.assertEqual(result["profiles"][REFERENCE]["log_sha256"],
                         hashlib.sha256(self.log.read_bytes()).hexdigest())

    def test_rejects_another_build_and_same_mask(self):
        self.log.write_text(self.reference + self.release.replace(BUILD_ID, "e" * 40), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "No release run"):
            self.compare()
        self.log.write_text(self.reference + self.release.replace("9007199254740863", "33554303"), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "same optimization mask"):
            self.compare()

    def test_requires_applied_mask_and_complete_battle(self):
        cases = (
            (self.release.replace(report.BATTLE_END, report.BATTLE_INTERRUPTED), "was interrupted"),
            (self.release.replace(report.BATTLE_END + "\n", ""), "No completed battle"),
            (self.release.replace("battle_mask=9007199254740863 requested", "battle_mask=123 requested"),
             "effective optimization masks"),
            (self.release.replace("window_ms=5000", "window_ms=4999"), "Incomplete GPU window"),
            (self.release.replace("frames=120", "frames=18446744073709551616"), "Malformed GPU window"),
        )
        for release_text, error in cases:
            with self.subTest(error=error):
                self.log.write_text(self.reference + release_text, encoding="utf-8")
                with self.assertRaisesRegex(ValueError, error):
                    self.compare()

    def test_explicit_run_selection_and_window_prefix(self):
        current = boot(RELEASE, "2-2", 256, battle(256, [(120, 5000)]))
        another = boot(RELEASE, "3-3", 256, battle(256, [(140, 5000)]))
        self.log.write_text(self.reference + current + another, encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "Multiple release runs"):
            self.compare()
        with self.assertRaisesRegex(ValueError, "Window counts differ"):
            self.compare(selected=(None, "2-2"))
        with self.assertRaisesRegex(ValueError, "only 1"):
            self.compare(windows=2, selected=(None, "2-2"))
        result = self.compare(windows=1, selected=(None, "2-2"))
        self.assertEqual(result["profiles"][REFERENCE]["available_windows"], 2)
        self.assertEqual(result["profiles"][REFERENCE]["window_count"], 1)
        self.assertEqual(result["profiles"][RELEASE]["aggregate_fps"], 24)

    def test_selected_battle_excludes_windows_outside_its_loop(self):
        reference = boot(REFERENCE, "1-1", 12, battle(12, [(200, 5000)]), battle(12, [(50, 5000)]))
        release = boot(RELEASE, "2-2", 15, battle(15, [(230, 5000)]), battle(15, [(60, 5000)]))
        self.log.write_text(reference + release + frame_line(200, 5000) + "\n", encoding="utf-8")
        result = self.compare(number=2)
        self.assertEqual(result["profiles"][REFERENCE]["aggregate_fps"], 10)
        self.assertEqual(result["profiles"][RELEASE]["aggregate_fps"], 12)

    def test_cli_writes_new_report_from_two_separate_logs(self):
        self.log.write_text(self.reference, encoding="utf-8")
        release = self.root / "release.log"
        release.write_text(self.release, encoding="utf-8")
        output = self.root / "comparison.json"
        command = [sys.executable, report.__file__, "--manifest", str(self.manifest),
                   "--log", str(self.log), "--log", str(release), "--scenario", "same save",
                   "--output", str(output)]
        result = subprocess.run(command, check=True, capture_output=True, text=True)
        self.assertIn("release: 12.00 FPS (2 windows)", result.stdout)
        original = output.read_bytes()
        self.assertEqual(json.loads(original)["build_id"], BUILD_ID)
        retry = subprocess.run(command, capture_output=True, text=True)
        self.assertNotEqual(retry.returncode, 0)
        self.assertEqual(output.read_bytes(), original)


if __name__ == "__main__":
    unittest.main()
