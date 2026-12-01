"""Incremental build tests for generated Rangers sources."""

import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from compile_cache import dependency_paths, object_current, publish_object
from source_patches import prepare, sha256


class SwitchBuildInputs(unittest.TestCase):
    def test_failed_compile_keeps_matching_object_and_dependencies(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            output = root / "source.o"
            depfile = output.with_suffix(".d")
            output.write_bytes(b"old object")
            depfile.write_text("source.o: old.cpp\n")

            def failing(target, dependencies):
                target.write_bytes(b"incomplete")
                dependencies.write_text("source.o: new.cpp\n")
                raise RuntimeError("compiler failed")

            with self.assertRaisesRegex(RuntimeError, "compiler failed"):
                publish_object(output, failing)
            self.assertEqual(output.read_bytes(), b"old object")
            self.assertEqual(dependency_paths(depfile), [Path("old.cpp")])

            def missing_deps(target, dependencies):
                target.write_bytes(b"object only")

            with self.assertRaisesRegex(RuntimeError, "both outputs"):
                publish_object(output, missing_deps)
            self.assertEqual(output.read_bytes(), b"old object")
            self.assertEqual(dependency_paths(depfile), [Path("old.cpp")])

            def success(target, dependencies):
                target.write_bytes(b"new object")
                dependencies.write_bytes(b"source.o: new.cpp \\\r\n include\\ files/header.hpp\r\n")

            publish_object(output, success)
            self.assertEqual(output.read_bytes(), b"new object")
            self.assertEqual(dependency_paths(depfile), [Path("new.cpp"), Path("include files/header.hpp")])
            self.assertEqual(set(root.iterdir()), {output, depfile})

    def test_interrupted_publication_cannot_leave_a_false_cache_hit(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            output = root / "source.o"
            depfile = output.with_suffix(".d")
            source, flags = root / "source.cpp", root / "flags"
            for path in (source, flags, output):
                path.touch()
            source_name = source.as_posix().replace(" ", "\\ ")
            dependency = f"source.o: {source_name}\n"
            depfile.write_text(dependency)

            def compiled(target, dependencies):
                target.write_bytes(b"new object")
                dependencies.write_text(dependency)

            replace = Path.replace

            def interrupted(staged, destination):
                if destination == output:
                    raise OSError("interrupted during object replacement")
                return replace(staged, destination)

            with patch.object(Path, "replace", interrupted):
                with self.assertRaisesRegex(OSError, "interrupted"):
                    publish_object(output, compiled)
            self.assertFalse(output.exists())
            self.assertFalse(object_current(output, depfile, [source], flags))
            publish_object(output, compiled)
            self.assertTrue(object_current(output, depfile, [source], flags))

    def test_selecting_an_older_overlay_rebuilds(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source = root / "source.cpp"
            previous = root / "previous.cpp"
            flags = root / "flags"
            output = root / "source.o"
            depfile = root / "source.d"
            for path in (source, previous, flags, output):
                path.touch()
            old = output.stat().st_mtime - 20
            for path in (source, previous, flags):
                os.utime(path, (old, old))
            dependency = previous.as_posix().replace(" ", "\\ ")
            depfile.write_text(f"source.o: {dependency}\n", encoding="utf-8")
            self.assertTrue(object_current(output, depfile, [previous], flags))
            self.assertFalse(object_current(output, depfile, [source], flags))

    def test_patch_preparation_checks_preimages_and_published_results(self):
        windows_git = Path("C:/Program Files/Git/cmd/git.exe")
        git = str(windows_git) if windows_git.is_file() else shutil.which("git")
        self.assertIsNotNone(git)
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source = root / "original"
            source.mkdir()
            overlay = root / "output" / "sources"
            before, after = b"before\n", b"after\n"
            unit = source / "unit.cpp"
            unit.write_bytes(before.replace(b"\n", b"\r\n"))
            (source / "header.hpp").write_bytes(b"untouched\r\n")
            patch = root / "platform.patch"
            delta = b"--- a/unit.cpp\n+++ b/unit.cpp\n@@ -1 +1 @@\n-before\n+after\n"
            patch.write_bytes(delta)
            manifest = root / "manifest.json"
            manifest.write_text(json.dumps({"revision": "pinned", "groups": [{
                "patch": patch.name, "files": {"unit.cpp": {"before": sha256(before), "after": sha256(after)}}
            }]}), encoding="utf-8")

            with self.assertRaisesRegex(ValueError, "require upstream"):
                prepare(source, overlay, manifest, "other", git)
            receipt = prepare(source, overlay, manifest, "pinned", git)
            product = overlay / "unit.cpp"
            self.assertEqual(product.read_bytes(), after)
            self.assertEqual((overlay / "header.hpp").read_bytes(), b"untouched\r\n")
            stamp = product.stat().st_mtime_ns
            self.assertEqual(prepare(source, overlay, manifest, "pinned", git), receipt)
            self.assertEqual(product.stat().st_mtime_ns, stamp)

            product.write_bytes(b"stale\n")
            prepare(source, overlay, manifest, "pinned", git)
            self.assertEqual(product.read_bytes(), after)
            patch.write_bytes(delta.replace(b"+after", b"+unregistered"))
            with self.assertRaisesRegex(ValueError, "patched source differs"):
                prepare(source, overlay, manifest, "pinned", git)
            self.assertEqual(product.read_bytes(), after)
            patch.write_bytes(delta.replace(b"-before", b"-different"))
            with self.assertRaises(subprocess.CalledProcessError):
                prepare(source, overlay, manifest, "pinned", git)
            unit.write_bytes(b"changed input\n")
            with self.assertRaisesRegex(ValueError, "preimage differs"):
                prepare(source, overlay, manifest, "pinned", git)

    def test_patch_can_add_a_unit_without_overwriting_upstream(self):
        windows_git = Path("C:/Program Files/Git/cmd/git.exe")
        git = str(windows_git) if windows_git.is_file() else shutil.which("git")
        self.assertIsNotNone(git)
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source = root / "original"
            tree = source / "engine"
            tree.mkdir(parents=True)
            (tree / "existing.hpp").write_bytes(b"untouched\r\n")
            (source / "notes.txt").write_bytes(b"not a source\n")
            overlay = root / "output" / "sources"
            patch = root / "battle.patch"
            patch.write_bytes(b"--- /dev/null\n+++ b/engine/added.cpp\n@@ -0,0 +1 @@\n+int added;\n")
            manifest = root / "manifest.json"
            manifest.write_text(json.dumps({"revision": "pinned", "groups": [{
                "patch": patch.name, "files": {"engine/added.cpp": {
                    "before": None, "after": sha256(b"int added;\n")
                }}
            }]}), encoding="utf-8")
            kwargs = {"trees": ("engine",), "extensions": frozenset({".cpp", ".hpp"}), "normalize_mirror": True}
            prepare(source, overlay, manifest, "pinned", git, **kwargs)
            self.assertEqual((overlay / "engine/added.cpp").read_bytes(), b"int added;\n")
            self.assertEqual((overlay / "engine/existing.hpp").read_bytes(), b"untouched\n")
            self.assertFalse((overlay / "notes.txt").exists())
            (tree / "added.cpp").write_bytes(b"upstream addition\n")
            with self.assertRaisesRegex(ValueError, "added file conflicts with upstream"):
                prepare(source, overlay, manifest, "pinned", git, **kwargs)

    def test_explicit_overlay_pins_mirrored_sources_and_vendor_metadata(self):
        windows_git = Path("C:/Program Files/Git/cmd/git.exe")
        git = str(windows_git) if windows_git.is_file() else shutil.which("git")
        self.assertIsNotNone(git)
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source = root / "original"
            units = source / "units"
            units.mkdir(parents=True)
            header = units / "original.hpp"
            header.write_bytes(b"portable\r\n")
            (units / "plain.hpp").write_bytes(b"plain\r\n")
            license_file = source / "LICENSE"
            license_file.write_bytes(b"license\n")
            (root / "mapped.patch").write_bytes(
                b"--- a/target.hpp\n+++ b/target.hpp\n@@ -1 +1 @@\n-portable\n+checked\n")
            manifest = root / "manifest.json"
            manifest.write_text(json.dumps({
                "revision": "pinned",
                "inputs": {
                    "target.hpp": {"path": "units/original.hpp", "sha256": sha256(b"portable\n")},
                    "mirrored.hpp": {"path": "units/plain.hpp", "sha256": sha256(b"plain\n")},
                },
                "checks": {"LICENSE": sha256(b"license\n")},
                "groups": [{"patch": "mapped.patch", "files": {
                    "target.hpp": {"before": sha256(b"portable\n"), "after": sha256(b"checked\n")},
                }}],
            }), encoding="utf-8")
            overlay = root / "output" / "sources"
            prepare(source, overlay, manifest, "pinned", git, normalize_mirror=True)
            self.assertEqual({path.name for path in overlay.iterdir()}, {"target.hpp", "mirrored.hpp"})
            self.assertEqual((overlay / "target.hpp").read_bytes(), b"checked\n")
            self.assertEqual((overlay / "mirrored.hpp").read_bytes(), b"plain\n")
            license_file.write_bytes(b"changed")
            with self.assertRaisesRegex(ValueError, "pinned source input differs for LICENSE"):
                prepare(source, overlay, manifest, "pinned", git)
            license_file.write_bytes(b"license\n")
            (units / "plain.hpp").write_bytes(b"changed")
            with self.assertRaisesRegex(ValueError, "pinned source input differs for units/plain.hpp"):
                prepare(source, overlay, manifest, "pinned", git)


if __name__ == "__main__":
    unittest.main()
