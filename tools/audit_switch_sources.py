"""List historical labels in the sources, headers, and flags of a built Switch app."""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import subprocess

from compile_cache import dependency_paths


ROOT = Path(__file__).resolve().parents[1]
LABEL = re.compile(r"(?<![a-z0-9])(?:E2E\d+|E610|perf515|M(?:9|1\d|2[0-7])|V(?:2[3-9]|[3-9]\d))(?![a-z0-9])",
                   re.IGNORECASE)
NODE = re.compile(r'^"[^"]+" \[label="([^"]+)"(?:, [^\]]+)?\]$', re.MULTILINE)
NINJA_DEPS = re.compile(r"^(.+): #deps (\d+), deps mtime \d+ \((\w+)\)$")
HEADER_SUFFIXES = {".h", ".hh", ".hpp", ".hxx", ".inc", ".inl", ".ipp", ".tcc"}


def verified_json(path: Path, expected: str) -> dict | list:
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != expected:
        raise ValueError(f"Build input changed: {path}")
    return json.loads(data)


def ninja_path(engine: Path, value: str) -> str:
    path = Path(value.replace("\\", "/"))
    if path.is_absolute() and path.is_relative_to(engine):
        path = path.relative_to(engine)
    return path.as_posix()


def ninja_nodes(build: Path, ninja: str, *targets: str) -> set[str]:
    graph = subprocess.check_output(
        [ninja, "-C", str(build), "-t", "graph", *targets],
        text=True, encoding="utf-8")
    return {ninja_path(build, label) for label in NODE.findall(graph)}


def product_units(engine: Path, manifest: dict, ninja: str) -> list[dict]:
    commands = verified_json(engine / "compile_commands.json", manifest["matrixgame_compile_commands_sha256"])
    nodes = ninja_nodes(engine, ninja, "matrixgame-integrated-app")
    units = [entry for entry in commands if ninja_path(engine, entry["output"]) in nodes]
    if not units or not any(Path(unit["file"]).name == "original_game.cpp" for unit in units):
        raise ValueError("The Ninja graph does not match the integrated application compile database")
    return units


def ninja_dependencies(engine: Path, objects: set[str], ninja: str) -> dict[str, list[Path]]:
    records = subprocess.check_output(
        [ninja, "-C", str(engine), "-t", "deps"], encoding="utf-8")
    dependencies = {}
    for record in records.strip().split("\n\n"):
        first, _, body = record.partition("\n")
        match = NINJA_DEPS.fullmatch(first)
        if not match:
            continue
        output, count, status = match.groups()
        output = ninja_path(engine, output)
        if output not in objects:
            continue
        paths = body.splitlines()
        if status != "VALID" or len(paths) != int(count):
            raise ValueError(f"Stale Ninja dependency record: {output}")
        dependencies[output] = [engine / path.strip() for path in paths]
    if missing := objects - dependencies.keys():
        raise ValueError(f"No Ninja dependency record for {sorted(missing)[0]}")
    return dependencies


def okgf_archive_inputs(rangers: dict, manifest: dict, ninja: str) -> tuple[set[Path], set[Path], str]:
    archives = {key: ROOT / rangers["object_inputs"][key] for key in ("okgf_archive", "softfloat_archive")}
    build = archives["okgf_archive"].parent
    targets = [archive.relative_to(build).as_posix() for archive in archives.values()]
    for key, archive in archives.items():
        with archive.open("rb") as stream:
            if hashlib.file_digest(stream, "sha256").hexdigest() != manifest[f"{key}_sha256"]:
                raise ValueError(f"Build input changed: {archive}")
    objects_by_archive = [{node for node in ninja_nodes(build, ninja, target)
                           if Path(node).suffix in {".o", ".obj"}} for target in targets]
    if not all(objects_by_archive):
        raise ValueError("An OKGF archive target has no object nodes in the Ninja graph")
    records = ninja_dependencies(build, set().union(*objects_by_archive), ninja)
    if any(not paths or paths[0].suffix != ".c" for paths in records.values()):
        raise ValueError("An OKGF object dependency record has no C source")
    sources = {paths[0] for paths in records.values()}
    library_headers = {path for paths in records.values() for path in paths[1:]}
    commands = subprocess.check_output(
        [ninja, "-C", str(build), "-t", "commands", *targets], text=True, encoding="utf-8")
    return sources, library_headers, commands


def audit(metadata: Path, ninja: str) -> dict:
    manifest = json.loads(metadata.read_bytes())
    engine = metadata.parent / "engine"
    rangers = verified_json(Path(manifest["rangers_report"]), manifest["rangers_report_sha256"])
    sources = verified_json(ROOT / rangers["object_inputs"]["effective_source_map"],
                            rangers["effective_source_map_sha256"])
    platform = ROOT / "port/switch/platform"
    rangers_units = {Path(original).stem: ROOT / source for original, source in sources.items()}
    rangers_objects = (ROOT / rangers["object_inputs"]["response_file"]).read_text(encoding="utf-8").splitlines()
    linked_rangers_sources = set()
    rangers_dependencies = set()
    for line in rangers_objects:
        obj = ROOT / line.strip('"')
        if obj.name == "package.o":
            continue
        depfile = obj.with_suffix(".d")
        paths = dependency_paths(depfile)
        if paths is None:
            raise ValueError(f"Missing or invalid Rangers dependency file: {depfile}")
        rangers_dependencies.update(ROOT / path for path in paths)
        if obj.parent.name == "upstream":
            linked_rangers_sources.add(rangers_units[obj.stem])
        elif obj.parent.name == "platform":
            linked_rangers_sources.add(platform / f"{obj.stem}.cpp")
        else:
            raise ValueError(f"Unrecognized Rangers object: {obj}")
    if len(linked_rangers_sources) != manifest["rangers_objects"]:
        raise ValueError("The Rangers response file does not match the recorded archive size")
    matrixgame_units = product_units(engine, manifest, ninja)
    matrixgame_objects = {ninja_path(engine, unit["output"]) for unit in matrixgame_units}
    matrixgame_dependencies = ninja_dependencies(engine, matrixgame_objects, ninja)
    okgf_sources, okgf_dependencies, okgf_commands = okgf_archive_inputs(rangers, manifest, ninja)
    dependencies = rangers_dependencies | okgf_dependencies
    dependencies.update(path for paths in matrixgame_dependencies.values() for path in paths)
    headers = {path.resolve() for path in dependencies if path.suffix.lower() in HEADER_SUFFIXES}
    headers = {path for path in headers if path.is_relative_to(ROOT) or path.is_relative_to(metadata.parent)}
    all_sources = {path.resolve() for path in linked_rangers_sources}
    all_sources.update(Path(unit["file"]).resolve() for unit in matrixgame_units)
    all_sources.update(path.resolve() for path in okgf_sources)
    aliases = {(ROOT / source).resolve(): original for original, source in sources.items()}
    vendor_roots = (
        (ROOT / "port/matrixgame/third_party").resolve(),
        (ROOT / "upstream/okgf/vendor").resolve(),
        (metadata.parent / "rangers/okgf-preparation/source/vendor").resolve(),
    )
    matches = {}
    counts = Counter()
    vendor_matches = {}
    vendor_counts = Counter()
    for path in sorted(all_sources | headers):
        source = path.read_bytes()
        original = aliases.get(path)
        if original and hashlib.sha256(source).hexdigest() != rangers["effective_sources_sha256"][original]:
            raise ValueError(f"Effective Rangers source changed since build: {original}")
        labels = Counter(match.group().lower() for match in LABEL.finditer(source.decode("utf-8")))
        labels.update(match.group().lower() for match in LABEL.finditer(path.name))
        if labels:
            name = original or (path.relative_to(ROOT) if path.is_relative_to(ROOT) else path).as_posix()
            matches[name] = dict(sorted(labels.items()))
            counts.update(labels)
            if any(path.is_relative_to(root) for root in vendor_roots):
                vendor_matches[name] = matches[name]
                vendor_counts.update(labels)
    defines = set(re.findall(r"(?:^|\s)-D([A-Z_0-9]+)", " ".join(
        [*manifest["rangers_toolchain"]["flags"], *(unit["command"] for unit in matrixgame_units), okgf_commands])))
    return {
        "scope": "Rangers, MatrixGame, OKGF and SoftFloat translation units, project header dependencies, and compiler definitions",
        "profile": manifest["profile"],
        "rangers_units": len(linked_rangers_sources),
        "matrixgame_units": len(matrixgame_units),
        "okgf_and_softfloat_units": len(okgf_sources),
        "project_headers": len(headers),
        "historical_defines": sorted(name for name in defines if LABEL.search(name)),
        "legacy_configuration_defines": sorted(
            name for name in defines if name.startswith("MATRIXGAME_INTEGRATED_")
            or name in {"MATRIXGAME_ISOLATED_TEST", "MATRIXGAME_FIXED_PRESET_NO_PERF_WRITER"}),
        "labels": dict(counts.most_common()),
        "product_labels": dict((counts - vendor_counts).most_common()),
        "vendor_labels": dict(vendor_counts.most_common()),
        "files": matches,
        "vendor_files": vendor_matches,
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--ninja", default="ninja")
    args = parser.parse_args()
    print(json.dumps(audit(args.build.resolve(), args.ninja), indent=2))
