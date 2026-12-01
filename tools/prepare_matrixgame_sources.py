"""Prepare the MatrixGame engine source overlay used by the Switch product."""

import argparse
from pathlib import Path
import subprocess

from source_patches import clean_revision, prepare


ROOT = Path(__file__).resolve().parents[1]


def main() -> None:
    windows_git = Path("C:/Program Files/Git/cmd/git.exe")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--git", default=str(windows_git) if windows_git.is_file() else "git")
    args = parser.parse_args()
    overlay = args.output.resolve()
    upstream = ROOT / "upstream/matrixgame"
    if overlay.is_relative_to((ROOT / "upstream").resolve()):
        parser.error("--output must be outside upstream")
    try:
        revision = clean_revision(upstream, args.git)
        audit = prepare(upstream, overlay, ROOT / "patches/matrixgame/manifest.json", revision, args.git,
                        trees=("MatrixGame", "MatrixLib"),
                        extensions=frozenset({".c", ".cpp", ".h", ".hpp", ".inl"}),
                        normalize_mirror=True)
    except subprocess.CalledProcessError as error:
        parser.exit(1, error.stderr or str(error))
    except ValueError as error:
        parser.exit(1, str(error) + "\n")
    print(f"Verified {len(audit['files'])} MatrixGame patch outputs")


if __name__ == "__main__":
    main()
