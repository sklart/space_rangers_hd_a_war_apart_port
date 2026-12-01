"""Validate and publish source overlays from ordered patch manifests."""
import hashlib
import json
from pathlib import Path, PurePosixPath
import subprocess
import tempfile


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def clean_revision(source: Path, git: str) -> str:
    checkout = str(source)
    status_git = git
    windows_git = Path("/mnt/c/Program Files/Git/cmd/git.exe")
    # A Windows checkout mounted in WSL retains Windows Git mode semantics.
    # Patch application still uses the caller's Git in its temporary tree.
    parts = source.resolve().parts
    if git == "git" and parts[:2] == ("/", "mnt") and len(parts) > 2 and len(parts[2]) == 1 and windows_git.is_file():
        checkout = subprocess.check_output(["wslpath", "-w", checkout], text=True).strip()
        status_git = str(windows_git)
    command = [status_git, "-C", checkout]
    revision = subprocess.check_output([*command, "rev-parse", "HEAD"], text=True).strip()
    if subprocess.check_output([*command, "status", "--porcelain"], text=True).strip():
        raise ValueError(f"{source.name} submodule has local changes")
    return revision


def relative_path(name: str) -> Path:
    path = PurePosixPath(name)
    if (not path.parts or path.is_absolute() or ".." in path.parts
            or path.as_posix() != name or ":" in name or "\\" in name):
        raise ValueError(f"invalid source path in patch manifest: {name}")
    return Path(path)


def write_changed(path: Path, data: bytes) -> None:
    if path.is_symlink():
        raise ValueError(f"source overlay symlink: {path}")
    if path.is_file() and path.read_bytes() == data:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


def prepare(source: Path, overlay: Path, manifest_file: Path, revision: str, git: str,
            *, trees: tuple[str, ...] = (), extensions: frozenset[str] = frozenset(),
            normalize_mirror: bool = False) -> dict:
    manifest_bytes = manifest_file.read_bytes()
    manifest = json.loads(manifest_bytes)
    if manifest["revision"] != revision:
        raise ValueError(f"{manifest_file.parent.name} patches require upstream {manifest['revision']}, found {revision}")
    original_files = {}
    for name, entry in manifest.get("inputs", {}).items():
        original_files[relative_path(name)] = verified_input(source, entry["path"], entry["sha256"])
    for name, checksum in manifest.get("checks", {}).items():
        verified_input(source, name, checksum)
    if "inputs" not in manifest:
        for tree in (source / name for name in (trees or ("",))):
            if tree.is_symlink() or not tree.is_dir():
                raise ValueError(f"invalid upstream source tree: {tree}")
            for path in tree.rglob("*"):
                relative = path.relative_to(source)
                if ".git" in relative.parts:
                    continue
                if path.is_symlink():
                    raise ValueError(f"upstream source symlink: {path}")
                if path.is_file() and (not extensions or path.suffix.lower() in extensions):
                    original_files[relative] = path

    patches = []
    expected = {}
    for group in manifest["groups"]:
        patch = manifest_file.parent / relative_path(group["patch"])
        patches.append(patch.resolve())
        for name, hashes in group["files"].items():
            path = relative_path(name)
            if path in expected:
                raise ValueError(f"conflicting patch groups for {name}")
            before = None
            if hashes["before"] is not None:
                if path not in original_files:
                    raise ValueError(f"missing upstream preimage for {name}")
                before = original_files[path].read_text(encoding="utf-8").encode("utf-8")
                if sha256(before) != hashes["before"]:
                    raise ValueError(f"upstream preimage differs for {name}")
            elif path in original_files:
                raise ValueError(f"added file conflicts with upstream: {name}")
            expected[path] = (before, hashes["after"])

    if overlay.is_symlink():
        raise ValueError(f"source overlay symlink: {overlay}")
    allowed_files = original_files.keys() | expected.keys()
    for path in overlay.rglob("*"):
        if path.is_symlink() or (path.is_file() and path.relative_to(overlay) not in allowed_files):
            raise ValueError(f"unexpected file in source overlay: {path}")

    audit = {"revision": revision, "manifest_sha256": sha256(manifest_bytes),
             "patch_sha256": {group["patch"]: sha256(patch.read_bytes())
                              for group, patch in zip(manifest["groups"], patches, strict=True)},
             "files": {path.as_posix(): checksum for path, (_, checksum) in expected.items()}}
    stamp = overlay.parent / "source-preparation.json"
    if stamp.is_symlink():
        raise ValueError(f"source overlay symlink: {stamp}")
    stamp_data = (json.dumps(audit, indent=2, sort_keys=True) + "\n").encode()
    cached = (stamp.is_file() and stamp.read_bytes() == stamp_data and
              all((overlay / path).is_file() and sha256((overlay / path).read_bytes()) == checksum
                  for path, (_, checksum) in expected.items()))
    if not cached:
        overlay.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="patch-", dir=overlay.parent) as temp:
            staging = Path(temp)
            for path, (before, _) in expected.items():
                if before is not None:
                    write_changed(staging / path, before)
            subprocess.run([git, "-c", "core.autocrlf=false", "apply", "--no-index",
                            "--whitespace=nowarn", *map(str, patches)], cwd=staging, check=True,
                           capture_output=True, encoding="utf-8", errors="replace")
            files = set()
            for path in staging.rglob("*"):
                if path.is_symlink():
                    raise ValueError(f"patch set wrote a symlink: {path.name}")
                if path.is_file():
                    files.add(path.relative_to(staging))
            if files != expected.keys():
                missing = ", ".join(sorted(path.as_posix() for path in expected.keys() - files))
                extra = ", ".join(sorted(path.as_posix() for path in files - expected.keys()))
                raise ValueError(f"patch output inventory mismatch (missing: {missing or '-'}, extra: {extra or '-'})")
            patched = {path: (staging / path).read_bytes() for path in files}
            for path, data in patched.items():
                if sha256(data) != expected[path][1]:
                    raise ValueError(f"patched source differs for {path.as_posix()}")
            for path, data in patched.items():
                write_changed(overlay / path, data)

    # Mirror the rest as well so original quote-includes see the same headers
    # from every translation unit, including units without a patch.
    for path in sorted(original_files.keys() - expected.keys()):
        data = original_files[path].read_bytes()
        write_changed(overlay / path, data.replace(b"\r\n", b"\n") if normalize_mirror else data)
    write_changed(stamp, stamp_data)
    return audit


def verified_input(source: Path, name: str, checksum: str) -> Path:
    path = source / relative_path(name)
    if not path.is_file() or path.is_symlink() or not path.resolve().is_relative_to(source.resolve()):
        raise ValueError(f"invalid pinned source input: {name}")
    if sha256(path.read_bytes().replace(b"\r\n", b"\n")) != checksum:
        raise ValueError(f"pinned source input differs for {name}")
    return path
