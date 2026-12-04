"""Content identities used to validate an input recording before game startup."""
import hashlib
import errno
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time
from .replay import RECORDING_VERSION


IDENTITY_VERSION = 1
BUILD_FIELDS = frozenset({"binary_sha256", "build_id", "effective_sources_sha256", "libraries"})
IDENTITY_FIELDS = BUILD_FIELDS | {"resources", "save", "configuration", "controller", "language",
                                 "seed", "presentation", "recording_version", "schema"}
GAME_DATA = ("CFG", "DATA", "Mods", "help")


def digest(path):
    for attempt in range(3):
        try:
            with path.open("rb") as stream:
                return hashlib.file_digest(stream, "sha256").hexdigest()
        except OSError as error:
            if error.errno != errno.ENODATA or attempt == 2:
                raise
            time.sleep(0.02)


def fingerprint(value):
    data = json.dumps(value, ensure_ascii=False, sort_keys=True, separators=(",", ":"))
    return hashlib.sha256(data.encode("utf-8")).hexdigest()


def stat_key(path):
    item = path.stat()
    return [item.st_dev, item.st_ino, item.st_size, item.st_mtime_ns, item.st_ctime_ns]


def resource_identity(game, cache_dir):
    """Rehash changed files, including content changes with a restored mtime."""
    cache_dir.mkdir(parents=True, exist_ok=True)
    cache = cache_dir / (fingerprint(str(game)) + ".json")
    try:
        previous = json.loads(cache.read_text(encoding="utf-8"))
    except (ValueError, FileNotFoundError):
        previous = {}
    if not isinstance(previous, dict):
        previous = {}
    entries = {}
    inputs = [game / subdir for subdir in GAME_DATA]
    inputs.extend(path for path in game.iterdir() if path.name.casefold().startswith("install")
                  and path.suffix.casefold() == ".txt")
    for root in inputs:
        if not root.exists():
            continue
        pending = [root]
        while pending:
            path = pending.pop()
            name = path.relative_to(game).as_posix()
            if path.is_dir():
                if path.is_symlink():
                    # Check the resolved branch without permitting filesystem cycles.
                    parents = {parent.resolve() for parent in path.parents if parent.is_relative_to(game)}
                    if path.resolve() in parents:
                        raise ValueError(f"cyclic game resource directory: {name}")
                pending.extend(path.iterdir())
                continue
            if not path.is_file():
                raise ValueError(f"unreadable game resource: {name}")
            stamp = stat_key(path)
            saved = previous.get(name, {})
            cached_digest = saved.get("sha256") if isinstance(saved, dict) and saved.get("stat") == stamp else None
            checksum = cached_digest if isinstance(cached_digest, str) and re.fullmatch(r"[a-f0-9]{64}", cached_digest) else digest(path)
            if stat_key(path) != stamp:
                raise ValueError(f"game resource changed during verification: {name}")
            entries[name] = {"stat": stamp, "sha256": checksum}
    if entries != previous:
        with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=cache_dir,
                                         delete=False) as output:
            temporary = Path(output.name)
            json.dump(entries, output, ensure_ascii=False, sort_keys=True)
        try:
            temporary.replace(cache)
        finally:
            temporary.unlink(missing_ok=True)
    return {"files": len(entries), "sha256": fingerprint({name: row["sha256"] for name, row in entries.items()})}


def runtime_env(binary, inherited):
    """Use the verified OKGF and discard inherited ELF loader overrides."""
    if binary.suffix.casefold() == ".exe":
        return dict(inherited)
    env = {name: value for name, value in inherited.items()
           if name not in ("LD_PRELOAD", "LD_AUDIT", "LD_LIBRARY_PATH")}
    env["LD_LIBRARY_PATH"] = str(binary.parent / "okgf")
    return env


def library_identity(binary, build_report):
    if build_report.get("target") == "windows":
        # checked_build verified the files that the Windows loader finds beside the executable.
        return build_report["libraries"]
    env = runtime_env(binary, os.environ)
    env["LC_ALL"] = "C"
    output = subprocess.check_output(["ldd", str(binary)], env=env, text=True, timeout=30)
    libraries = {}
    for line in output.splitlines():
        if "=> not found" in line:
            raise ValueError(f"unresolved host library: {line.strip()}")
        match = re.match(r"\s*(?:(\S+)\s+=>\s+)?(/.+?)\s+\(0x[0-9a-f]+\)", line)
        if match:
            path = Path(match[2])
            libraries[match[1] or path.name] = digest(path)
    if libraries.get("libokgf.so") != build_report.get("okgf_library_sha256") or not libraries:
        raise ValueError("the loaded OKGF does not match the host build report")
    return libraries


def controller_identity(files, config):
    controller = {"profile": "Hybrid", "swap_ab": False, "file_sha256": None}
    for name in ("controller.ini", "controller.ini.bak"):
        source = next((path for path, target in files.items() if target.name == name), None)
        if source is None or source.stat().st_size > 1024:
            continue
        try:
            version, profile, deadzone, speed, invert_x, invert_y, acceleration, swap = source.read_text(
                encoding="ascii").split()
            bits = [int(value) for value in (profile, invert_x, invert_y, acceleration, swap)]
            if (int(version) != 1 or any(bit not in (0, 1) for bit in bits) or
                    not 0 <= int(deadzone) <= 30000 or not 100 <= float(speed) <= 2000):
                continue
        except (ValueError, UnicodeError):
            continue
        controller.update(profile="Cursor" if bits[0] else "Hybrid", swap_ab=bool(bits[-1]),
                          file_sha256=config[name])
        break
    return controller


def replay_identity(binary, build_report, binary_hash, files, hashes, game, cache_dir, seed, fps):
    config = {target.name: hashes[source] for source, target in files.items() if target.parent.name == "config"}
    save = next(({"name": target.name, "sha256": hashes[source]}
                 for source, target in files.items() if target.parent.name == "save"), None)
    return {
        "schema": IDENTITY_VERSION,
        "recording_version": RECORDING_VERSION,
        "binary_sha256": binary_hash,
        "build_id": build_report["build_id"],
        "effective_sources_sha256": fingerprint({
            key: build_report.get(key) for key in ("git_head", "compiled_sources_sha256",
                "compiled_units", "compiled_dependencies_sha256", "hostview_header_sha256",
                "source_preparation", "compile_flags")
        }),
        "libraries": library_identity(binary, build_report),
        "resources": resource_identity(game, cache_dir),
        "save": save,
        "configuration": config,
        "controller": controller_identity(files, config),
        "language": {"override": config.get("Lang.txt"), "configuration": config.get("CFG.TXT")},
        "seed": seed,
        "presentation": {"size": [1280, 720], "pixel_format": "RGB565", "fps": fps,
                         "cadence": "rgb565-sdl"},
    }


def replay_differences(expected, actual):
    if (not isinstance(expected, dict) or set(expected) != IDENTITY_FIELDS or
            expected.get("schema") != IDENTITY_VERSION):
        raise ValueError("unsupported or incomplete replay identity")
    expected = dict(expected)
    if isinstance(expected["presentation"], dict) and "cadence" not in expected["presentation"]:
        # Version 1.1 recording already used this cadence in its SDL window.
        expected["presentation"] = dict(expected["presentation"], cadence="rgb565-sdl")
    return [{"field": field, "recorded": expected[field], "current": actual[field]}
            for field in sorted(IDENTITY_FIELDS) if expected[field] != actual[field]]
