"""Prepare the pinned Rangers source overlay used by the Switch product."""

import argparse
from pathlib import Path
from source_patches import clean_revision, prepare


PORTABLE_REPLACEMENTS = {
    "EC_HsFile.cpp": "original EC_HsFile API backed by portable ec_file_adapter.cpp",
}


def original_units(game: Path, *, include_entrypoint: bool = False) -> list[Path]:
    sources = sorted((game / "src").glob("*.cpp"))
    if not include_entrypoint:
        sources.remove(game / "src/program.cpp")
    return [*sources, game / "runtime/runtime.cpp"]


def prepare_game(root: Path, overlay: Path, revision: str, git: str) -> dict:
    return prepare(root / "upstream/cpp/src", overlay, root / "patches/rangers/manifest.json", revision, git)


def prepare_runtime(root: Path, overlay: Path, revision: str, git: str) -> dict:
    return prepare(root, overlay, root / "patches/rangers-runtime/manifest.json", revision, git,
                   normalize_mirror=True)


if __name__ == "__main__":
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=root / "build/checks/rangers-source/source-overlay")
    parser.add_argument("--runtime-output", type=Path)
    parser.add_argument("--git", default="git")
    args = parser.parse_args()
    overlay = args.output.resolve()
    if not overlay.is_relative_to((root / "build").resolve()) or overlay == (root / "build").resolve():
        parser.error("--output must be a dedicated source overlay under build")
    runtime = args.runtime_output.resolve() if args.runtime_output is not None else None
    if runtime is not None and (not runtime.parent.is_relative_to((root / "build").resolve())
                                or runtime.parent in (overlay.parent, (root / "build").resolve())
                                or runtime.is_relative_to(overlay) or overlay.is_relative_to(runtime)):
        parser.error("--runtime-output must be in a separate build subdirectory")
    upstream = root / "upstream/cpp"
    revision = clean_revision(upstream, args.git)
    audit = prepare_game(root, overlay, revision, args.git)
    print(f"Verified {len(audit['files'])} patched Rangers files in {overlay}")
    if runtime is not None:
        audit = prepare_runtime(root, runtime, revision, args.git)
        print(f"Verified {len(audit['files'])} patched Rangers runtime files in {runtime}")
