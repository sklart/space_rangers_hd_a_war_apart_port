"""Prepare the checked MatrixLib CPU sources used by the Switch product."""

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
    if overlay.is_relative_to((ROOT / "upstream").resolve()):
        parser.error("--output must be outside upstream")
    try:
        revision = clean_revision(ROOT / "upstream/matrixgame", args.git)
        audit = prepare(ROOT, overlay, ROOT / "patches/matrixlib-core/manifest.json",
                        revision, args.git, normalize_mirror=True)
    except subprocess.CalledProcessError as error:
        parser.exit(1, error.stderr or str(error))
    except (OSError, ValueError) as error:
        parser.exit(1, str(error) + "\n")
    print(f"Verified {len(audit['files'])} MatrixLib Core patch outputs")


if __name__ == "__main__":
    main()
