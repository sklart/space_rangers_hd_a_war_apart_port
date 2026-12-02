import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import renderer_profile_report as report


class RendererProfileReportTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.capture = self.root / "capture"
        self.capture.mkdir()
        (self.capture / "draw-states-0.bin").write_bytes(b"fixture")
        self.order = self.capture / "draw-order-0.csv"
        self.header = ",".join(report.ORDER_GEOMETRY_COLUMNS)
        self.order.write_text(f"{self.header}\n0,draw\n1,draw\n", encoding="utf-8")
        self.inputs = report.capture_inputs(self.capture)
        for arch in report.ARCHITECTURES:
            directory = self.root / arch
            directory.mkdir()
            (directory / "draw-replay").write_bytes(arch.encode("ascii"))

    def write_replay(self, arch, *, draws=2, descriptors=9, color=5, depth=2, release_mask=322):
        metrics = ((2, 1), (16, descriptors), (2, 1), (8, color), (2, depth), (2, 1))
        counts = " ".join(f"{name}={a}->{b}" for name, (a, b) in zip(report.METRICS, metrics, strict=True))
        (self.root / arch / "draw-replay.log").write_text(
            f"HAL_PROFILE_MASKS reference=16777087 release={release_mask}\n"
            f"HAL_PROFILE_COMPARISON draws={draws} {counts} MODEL_350_DRAWS_PER_LIST\n"
            "actual HAL map state replay draws=2 unique=2 failures=0 CPU_ONLY NO_DEKO_GPU NO_SWITCH_HARDWARE\n",
            encoding="utf-8",
        )

    def test_address_dependent_count_can_differ(self):
        self.write_replay("host", descriptors=8)
        self.write_replay("arm64", descriptors=9)
        summary = report.comparison(self.capture, self.root, self.inputs)
        self.assertEqual(summary["capture"], self.inputs)
        self.assertEqual(summary["architectures"]["host"]["totals"]["image_descriptors"], [16, 8])
        self.assertEqual(summary["architectures"]["arm64"]["totals"]["image_descriptors"], [16, 9])

    def test_capture_changes_after_prepare_are_rejected(self):
        self.order.write_text(f"{self.header}\n1,draw\n0,draw\n", encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "changed during replay"):
            report.comparison(self.capture, self.root, self.inputs)

    def test_existing_reports_are_preserved(self):
        destination = self.root / "profile-comparison.json"
        report.write_json(destination, {"run": 1})
        original = destination.read_bytes()
        with self.assertRaises(FileExistsError):
            report.write_json(destination, {"run": 2})
        self.assertEqual(destination.read_bytes(), original)

    def test_requires_matching_order_files(self):
        (self.capture / "draw-order-1.csv").write_bytes(b"extra")
        with self.assertRaisesRegex(ValueError, "No paired draw states"):
            report.capture_inputs(self.capture)
        self.order.unlink()
        with self.assertRaisesRegex(ValueError, "No paired draw order"):
            report.capture_inputs(self.capture)

    def test_requires_geometry_columns_before_compiling_replay(self):
        for header in ("state,topology,indexed", self.header.replace("base,minimum", "minimum,base")):
            with self.subTest(header=header):
                self.order.write_text(f"{header}\n0,draw\n", encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "geometry columns"):
                    report.capture_inputs(self.capture)

    def test_rejects_mismatched_results(self):
        self.write_replay("host")
        cases = (
            ({"draws": 1}, "Draw count differs"),
            ({"release_mask": 442}, "different profile masks"),
            ({"color": 6}, "disagree on color_commands"),
            ({"color": 9}, "Unexpected color_commands"),
            ({"depth": 1}, "Unexpected depth_binds"),
        )
        for changes, error in cases:
            with self.subTest(changes=changes):
                self.write_replay("arm64", **changes)
                with self.assertRaisesRegex(ValueError, error):
                    report.comparison(self.capture, self.root, self.inputs)


if __name__ == "__main__":
    unittest.main()
