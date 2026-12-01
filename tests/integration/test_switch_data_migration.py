import errno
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
import migrate_switch_data as migration


class MigrationTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.old = self.root / migration.OLD_PROFILE
        self.write(self.old / "config/cfg.txt", b"cfg")
        self.write(self.old / "config/Save/AutoSave.sav", b"save")
        self.write(self.old / "logs/stdout.log", b"private log")
        self.write(self.root / "game/data.pkg", b"original resource")

    @staticmethod
    def write(path, data):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)

    def plan(self, profile):
        return migration.plan(self.root, migration.OLD_PROFILE, profile)

    def test_explicit_target_and_repeat(self):
        entries = self.plan("testing")
        self.assertFalse((self.root / "profiles").exists())
        migration.apply(self.root, entries, "testing")
        target = self.root / "profiles/testing"
        self.assertEqual((target / "config/CFG.TXT").read_bytes(), b"cfg")
        self.assertEqual((target / "save/AutoSave.sav").read_bytes(), b"save")
        self.assertFalse((target / "logs").exists())
        self.assertFalse((self.root / "save").exists())
        self.assertTrue(all(entry[3] for entry in self.plan("testing")))

    def test_conflict_never_changes_existing_data(self):
        existing = self.root / "save/autosave.SAV"
        self.write(existing, b"existing")
        with self.assertRaisesRegex(ValueError, "different data"):
            self.plan("production")
        self.assertEqual(existing.read_bytes(), b"existing")
        self.assertFalse((self.root / "config").exists())

    def test_duplicate_legacy_names_with_different_content(self):
        self.write(self.old / "save/autosave.sav", b"other")
        with self.assertRaisesRegex(ValueError, "Conflicting legacy copies"):
            self.plan("production")

    def test_apply_cannot_use_another_profiles_plan(self):
        for planned, selected in (("testing", "production"), ("production", "testing")):
            with self.subTest(planned=planned, selected=selected):
                with self.assertRaisesRegex(ValueError, "selected profile"):
                    migration.apply(self.root, self.plan(planned), selected)
        self.assertFalse((self.root / "profiles").exists())
        self.assertFalse((self.root / "config").exists())
        self.assertFalse((self.root / "save").exists())

    def test_failure_after_first_publish_rolls_back(self):
        entries = self.plan("production")
        publish = migration.publish

        def fail_on_save(staged, destination):
            if destination.suffix == ".sav":
                raise OSError(errno.ENOSPC, "disk full")
            publish(staged, destination)

        with patch.object(migration, "publish", side_effect=fail_on_save):
            with self.assertRaises(OSError):
                migration.apply(self.root, entries, "production")
        self.assertFalse((self.root / "config/CFG.TXT").exists())
        self.assertFalse((self.root / "save/AutoSave.sav").exists())
        self.assertEqual((self.old / "config/Save/AutoSave.sav").read_bytes(), b"save")
        self.assertEqual((self.root / "game/data.pkg").read_bytes(), b"original resource")
        self.assertFalse(list(self.root.glob(".migration-*")))

    def test_rejects_profile_paths_and_binding_to_product_directories(self):
        for name in ("../outside", "config", "game", "profiles"):
            with self.subTest(name=name), self.assertRaises(ValueError):
                migration.plan(self.root, name, "production")

    def test_rollback_preserves_settings_edited_after_publication(self):
        config = self.root / "config/CFG.TXT"
        entries = self.plan("production")
        publish = migration.publish

        def edit_settings_then_fail(staged, destination):
            if destination.suffix == ".sav":
                config.write_bytes(b"edited")
                raise OSError(errno.ENOSPC, "disk full")
            publish(staged, destination)

        with patch.object(migration, "publish", side_effect=edit_settings_then_fail):
            with self.assertRaisesRegex(OSError, "changed after publication"):
                migration.apply(self.root, entries, "production")
        self.assertEqual(config.read_bytes(), b"edited")

    def test_receipt_only_tracks_files_created_by_this_run(self):
        target = self.root / "profiles/testing"
        self.write(target / "config/CFG.TXT", b"cfg")
        receipt = migration.apply(self.root, self.plan("testing"), "testing")
        self.assertIsNotNone(receipt)
        undo_plan = migration.plan_undo(self.root, "testing", receipt)
        self.assertEqual(len(undo_plan), 1)
        save, backup, _, _, done = undo_plan[0]
        self.assertFalse(done)
        self.assertEqual(save.read_bytes(), b"save")
        self.assertFalse(backup.exists())
        with self.assertRaisesRegex(ValueError, "receipt does not exist"):
            migration.plan_undo(self.root, "production", receipt)
        migration.undo(self.root, "testing", receipt)
        self.assertFalse(save.exists())
        self.assertEqual(backup.read_bytes(), b"save")
        self.assertEqual((target / "config/CFG.TXT").read_bytes(), b"cfg")
        self.assertEqual((self.old / "config/Save/AutoSave.sav").read_bytes(), b"save")
        self.assertTrue(migration.plan_undo(self.root, "testing", receipt)[0][4])
        migration.undo(self.root, "testing", receipt)
        self.assertEqual(backup.read_bytes(), b"save")

    def test_command_line_previews_and_applies_undo(self):
        command = [sys.executable, migration.__file__, "--root", str(self.root), "--target", "testing"]
        def invoke(*args):
            return subprocess.check_output([*command, *args], text=True)

        self.assertIn("copy", invoke())
        self.assertFalse((self.root / "profiles").exists())
        receipt = invoke("--apply").split("Receipt: ")[1].strip()
        save = self.root / "profiles/testing/save/AutoSave.sav"
        self.assertIn("archive", invoke("--undo", receipt))
        self.assertEqual(save.read_bytes(), b"save")
        self.assertIn("archive", invoke("--undo", receipt, "--apply"))
        self.assertFalse(save.exists())
        self.assertIn("archived", invoke("--undo", receipt))

    def test_modified_files_stop_undo_before_moving_any_file(self):
        receipt = migration.apply(self.root, self.plan("production"), "production")
        save = self.root / "save/AutoSave.sav"
        self.write(save, b"played")
        with self.assertRaisesRegex(ValueError, "Imported file was changed"):
            migration.undo(self.root, "production", receipt)
        self.assertEqual(save.read_bytes(), b"played")
        self.assertEqual((self.root / "config/CFG.TXT").read_bytes(), b"cfg")
        self.assertFalse((self.root / f"runtime/migrations/{receipt}-rollback").exists())

    def test_interrupted_undo_can_resume(self):
        receipt = migration.apply(self.root, self.plan("production"), "production")
        publish = migration.publish

        def fail_on_save(source, backup):
            if source.suffix == ".sav":
                raise OSError(errno.ENOSPC, "disk full")
            publish(source, backup)

        with patch.object(migration, "publish", side_effect=fail_on_save):
            with self.assertRaises(OSError):
                migration.undo(self.root, "production", receipt)
        self.assertTrue(migration.plan_undo(self.root, "production", receipt)[0][4])
        migration.undo(self.root, "production", receipt)
        self.assertTrue(all(entry[4] for entry in migration.plan_undo(self.root, "production", receipt)))

    def test_existing_distinct_backup_is_not_overwritten(self):
        receipt = migration.apply(self.root, self.plan("production"), "production")
        source, backup, *_ = migration.plan_undo(self.root, "production", receipt)[0]
        backup.parent.mkdir(parents=True)
        shutil.copy2(source, backup)
        with self.assertRaisesRegex(ValueError, "destination already exists"):
            migration.undo(self.root, "production", receipt)
        self.assertEqual(source.read_bytes(), b"cfg")
        self.assertEqual(backup.read_bytes(), b"cfg")

    @unittest.skipIf(os.name == "nt", "Windows uses a single exclusive rename")
    def test_undo_resumes_after_link_before_source_unlink(self):
        receipt = migration.apply(self.root, self.plan("production"), "production")
        source, backup, *_ = migration.plan_undo(self.root, "production", receipt)[0]
        backup.parent.mkdir(parents=True)
        os.link(source, backup)
        self.assertTrue(source.samefile(backup))
        migration.undo(self.root, "production", receipt)
        self.assertFalse(source.exists())
        self.assertEqual(backup.read_bytes(), b"cfg")

    def test_malformed_receipt_cannot_move_game_data(self):
        receipt = migration.apply(self.root, self.plan("production"), "production")
        journal = self.root / f"runtime/migrations/{receipt}.json"
        data = json.loads(journal.read_text(encoding="utf-8"))
        data["files"][0]["path"] = "game/data.pkg"
        journal.write_text(json.dumps(data), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "Invalid file path"):
            migration.undo(self.root, "production", receipt)
        self.assertEqual((self.root / "game/data.pkg").read_bytes(), b"original resource")

    def test_receipt_failure_rolls_back_published_files(self):
        entries = self.plan("production")
        publish = migration.publish

        def fail_on_receipt(source, destination):
            if destination.suffix == ".json":
                raise OSError(errno.ENOSPC, "disk full")
            publish(source, destination)

        with patch.object(migration, "publish", side_effect=fail_on_receipt):
            with self.assertRaises(OSError):
                migration.apply(self.root, entries, "production")
        self.assertFalse((self.root / "config/CFG.TXT").exists())
        self.assertFalse((self.root / "save/AutoSave.sav").exists())
        self.assertFalse(list((self.root / "runtime/migrations").glob("*.json")))


if __name__ == "__main__":
    unittest.main()
