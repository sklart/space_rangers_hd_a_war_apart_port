#!/usr/bin/env python3
"""Transfer selected legacy user data on a mounted Switch SD card."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import tempfile
import uuid


OLD_PROFILE = "integrated-e2e516-test-v30"
CONFIG_FILES = ("CFG.TXT", "controller.ini", "newgame.txt")
CONFIG_NAMES = frozenset(name.casefold() for name in CONFIG_FILES)


def kind(path):
    try:
        info = path.lstat()
    except FileNotFoundError:
        return None
    attributes = getattr(info, "st_file_attributes", 0)
    if stat.S_ISLNK(info.st_mode) or attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT:
        raise ValueError(f"Portable data path is a link or reparse point: {path}")
    if stat.S_ISDIR(info.st_mode):
        return "directory"
    if stat.S_ISREG(info.st_mode):
        return "file"
    raise ValueError(f"Unsupported filesystem object: {path}")


def child(parent, name):
    parent_kind = kind(parent)
    if parent_kind is None:
        return parent / name
    if parent_kind != "directory":
        raise ValueError(f"Expected directory: {parent}")
    matches = [path for path in parent.iterdir() if path.name.casefold() == name.casefold()]
    if len(matches) > 1:
        raise ValueError(f"Ambiguous case-insensitive name: {parent / name}")
    return matches[0] if matches else parent / name


def fingerprint(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def check_root(root):
    if kind(root) != "directory":
        raise ValueError(f"Port root does not exist: {root}")
    for parent in root.parents:
        kind(parent)


def target_root(root, profile):
    if profile == "production":
        return root
    if profile == "testing":
        return child(child(root, "profiles"), "testing")
    raise ValueError(f"Unknown migration profile: {profile}")


def ensure_directories(root, parts):
    current = root
    for part in parts:
        current = child(current, part)
        current.mkdir(exist_ok=True)
        if kind(current) != "directory":
            raise ValueError(f"Expected destination directory: {current}")
    return current


def allowed_file(parts):
    if len(parts) != 2:
        return False
    folder, name = parts
    if not name or name in {".", ".."} or any(c in name for c in "/\\:"):
        return False
    return ((folder.casefold() == "config" and name.casefold() in CONFIG_NAMES) or
            (folder.casefold() == "save" and Path(name).suffix.casefold() == ".sav"))


def plan(root, legacy_name, profile):
    if (not legacy_name or legacy_name in {".", ".."} or
            any(c in legacy_name for c in "/\\:") or
            legacy_name.casefold() in {"game", "config", "save", "logs", "runtime", "cache", "profiles"}):
        raise ValueError("Legacy profile must be the name of a separate directory under the port root")
    check_root(root)
    legacy = child(root, legacy_name)
    if kind(legacy) != "directory":
        raise ValueError(f"Legacy profile does not exist: {legacy}")
    config = child(legacy, "config")
    if kind(config) != "directory":
        raise ValueError(f"Legacy profile has no config directory: {legacy}")
    target = target_root(root, profile)
    target_config = child(target, "config")
    target_save = child(target, "save")
    candidates = []
    for name in CONFIG_FILES:
        source = child(config, name)
        source_kind = kind(source)
        if source_kind == "file":
            candidates.append((source, child(target_config, name)))
        elif source_kind is not None:
            raise ValueError(f"Expected settings file: {source}")
    for folder in (child(config, "save"), child(legacy, "save")):
        if kind(folder) is None:
            continue
        if kind(folder) != "directory":
            raise ValueError(f"Expected save directory: {folder}")
        for path in sorted(folder.iterdir()):
            if path.suffix.casefold() == ".sav" and kind(path) == "file":
                candidates.append((path, child(target_save, path.name)))
    planned = {}
    for source, destination in candidates:
        digest = fingerprint(source)
        key = str(destination).casefold()
        if key in planned and planned[key][2] != digest:
            raise ValueError(f"Conflicting legacy copies for {destination}")
        existing = kind(destination)
        if existing and (existing != "file" or fingerprint(destination) != digest):
            raise ValueError(f"Destination already contains different data: {destination}")
        planned[key] = (source, destination, digest, existing is not None)
    return list(planned.values())


def publish(staged, destination):
    # Windows rename is exclusive and supports FAT/exFAT. On other hosts a
    # hard link supplies the same atomic no-replace semantics where supported.
    if os.name == "nt":
        staged.rename(destination)
    else:
        os.link(staged, destination)


def apply(root, entries, profile):
    check_root(root)
    target = target_root(root, profile)
    for _, destination, _, _ in entries:
        if not destination.is_relative_to(target) or not allowed_file(destination.relative_to(target).parts):
            raise ValueError(f"Destination is not a user file in the selected profile: {destination}")
    required = sum(source.stat().st_size for source, _, _, done in entries if not done)
    if required > shutil.disk_usage(root).free:
        raise OSError("Insufficient free space on the SD card")
    created = []
    with tempfile.TemporaryDirectory(prefix=".migration-", dir=root) as directory:
        staged = []
        for source, destination, digest, done in entries:
            if done:
                continue
            temporary = Path(directory) / str(len(staged))
            with source.open("rb") as src, temporary.open("xb") as dst:
                shutil.copyfileobj(src, dst)
                dst.flush()
                os.fsync(dst.fileno())
            if fingerprint(temporary) != digest:
                raise OSError(f"Source changed while copying: {source}")
            staged.append((temporary, destination, digest))
        try:
            for temporary, destination, digest in staged:
                relative = destination.relative_to(root)
                current = ensure_directories(root, relative.parts[:-1])
                destination = child(current, relative.name)
                if kind(destination) is not None:
                    raise FileExistsError(destination)
                publish(temporary, destination)
                created.append((destination, digest))
            if not created:
                return None
            receipt_id = uuid.uuid4().hex
            receipt_directory = ensure_directories(root, (*target.relative_to(root).parts, "runtime", "migrations"))
            receipt = {
                "schema": 1,
                "id": receipt_id,
                "profile": profile,
                "files": [{"path": destination.relative_to(target).as_posix(), "sha256": digest,
                           "mtime_ns": destination.stat().st_mtime_ns} for destination, digest in created],
            }
            temporary_receipt = Path(directory) / "receipt.json"
            with temporary_receipt.open("x", encoding="utf-8") as stream:
                json.dump(receipt, stream, ensure_ascii=False, indent=2)
                stream.write("\n")
                stream.flush()
                os.fsync(stream.fileno())
            publish(temporary_receipt, receipt_directory / f"{receipt_id}.json")
            return receipt_id
        except (OSError, ValueError, KeyboardInterrupt) as error:
            failures = []
            for destination, digest in reversed(created):
                try:
                    destination_kind = kind(destination)
                    if destination_kind is None:
                        continue
                    if destination_kind != "file" or fingerprint(destination) != digest:
                        raise ValueError("the file was changed after publication")
                    destination.unlink()
                except (OSError, ValueError) as cleanup:
                    failures.append(f"{destination}: {cleanup}")
            if failures:
                raise OSError(f"{error}. Cleanup failed for {'; '.join(failures)}") from error
            raise


def plan_undo(root, profile, receipt_id):
    check_root(root)
    if len(receipt_id) != 32 or any(c not in "0123456789abcdef" for c in receipt_id):
        raise ValueError("Invalid migration receipt ID")
    target = target_root(root, profile)
    receipts = child(child(target, "runtime"), "migrations")
    receipt = child(receipts, f"{receipt_id}.json")
    if kind(receipt) != "file":
        raise ValueError(f"Migration receipt does not exist: {receipt}")
    data = json.loads(receipt.read_text(encoding="utf-8"))
    if (not isinstance(data, dict) or data.get("schema") != 1 or data.get("id") != receipt_id or
            data.get("profile") != profile or not isinstance(data.get("files"), list) or not data["files"]):
        raise ValueError(f"Invalid migration receipt: {receipt}")
    archive = child(receipts, f"{receipt_id}-rollback")
    entries = []
    seen = set()
    for item in data["files"]:
        if (not isinstance(item, dict) or not isinstance(item.get("path"), str) or
                not isinstance(item.get("sha256"), str) or not isinstance(item.get("mtime_ns"), int)):
            raise ValueError(f"Invalid file record in migration receipt: {receipt}")
        parts = item["path"].split("/")
        if not allowed_file(parts):
            raise ValueError(f"Invalid file path in migration receipt: {item['path']}")
        folder, name = parts
        key = item["path"].casefold()
        if key in seen:
            raise ValueError(f"Duplicate file path in migration receipt: {item['path']}")
        seen.add(key)
        source = child(child(target, folder), name)
        backup = child(child(archive, folder), name)
        digest, mtime = item["sha256"], item["mtime_ns"]
        has_source = check_before_undo(source, digest, mtime)
        has_backup = check_before_undo(backup, digest, mtime)
        if not (has_source or has_backup):
            raise ValueError(f"Imported file is missing: {source}")
        if has_source and has_backup and (os.name == "nt" or not source.samefile(backup)):
            raise ValueError(f"Rollback destination already exists: {backup}")
        entries.append((source, backup, digest, mtime, not has_source))
    return entries


def check_before_undo(path, digest, mtime):
    current = kind(path)
    if current is None:
        return False
    if current != "file" or path.stat().st_mtime_ns != mtime or fingerprint(path) != digest:
        raise ValueError(f"Imported file was changed: {path}")
    return True


def undo(root, profile, receipt_id):
    for source, backup, digest, mtime, done in plan_undo(root, profile, receipt_id):
        if done:
            continue
        directory = ensure_directories(root, backup.parent.relative_to(root).parts)
        backup = child(directory, backup.name)
        if not check_before_undo(source, digest, mtime):
            raise FileNotFoundError(source)
        if check_before_undo(backup, digest, mtime):
            if os.name == "nt" or not source.samefile(backup):
                raise FileExistsError(backup)
        else:
            publish(source, backup)
        # Windows rename already moved the file. POSIX link needs a separate
        # unlink, which is safe to retry when both names share the same inode.
        if os.name != "nt":
            if not source.samefile(backup):
                raise OSError(f"Rollback backup does not own the original file: {backup}")
            source.unlink()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True, help="Port directory on the mounted SD card")
    parser.add_argument("--legacy", default=OLD_PROFILE, help="Legacy subdirectory name")
    parser.add_argument("--target", choices=("testing", "production"), required=True)
    parser.add_argument("--undo", metavar="RECEIPT_ID", help="Move unchanged imported files to rollback storage")
    parser.add_argument("--apply", action="store_true", help="Perform the displayed action")
    args = parser.parse_args()
    root = args.root.absolute()
    try:
        if args.undo is not None:
            entries = plan_undo(root, args.target, args.undo)
            for source, backup, _, _, done in entries:
                print(f"{'archived' if done else 'archive'}  {source.relative_to(root)} -> {backup.relative_to(root)}")
            if args.apply:
                undo(root, args.target, args.undo)
        else:
            entries = plan(root, args.legacy, args.target)
            for source, destination, _, done in entries:
                print(f"{'present' if done else 'copy'}  {source.relative_to(root)} -> {destination.relative_to(root)}")
            if args.apply and any(not done for _, _, _, done in entries):
                receipt = apply(root, entries, args.target)
                print(f"Receipt: {receipt}")
    except (OSError, ValueError) as error:
        parser.exit(1, f"Migration stopped: {error}\n")


if __name__ == "__main__":
    main()
