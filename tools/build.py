"""Build Space Rangers from current sources for Switch, Linux or Windows."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

from build_switch_rangers import build_rangers

ROOT = Path(__file__).resolve().parents[1]


def digest(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def default_sdk() -> Path | None:
    if configured := os.environ.get("DEVKITPRO"):
        return Path(configured)
    conventional = Path("C:/devkitPro" if os.name == "nt" else "/opt/devkitpro")
    return conventional if (conventional / "devkitA64/bin").is_dir() else None


def build(args) -> None:
    output = args.build_dir.resolve()
    build_root = (ROOT / "build").resolve()
    if output == build_root or not output.is_relative_to(build_root):
        raise ValueError("use a dedicated repository build subdirectory")
    if not args.sdk:
        raise ValueError("set DEVKITPRO or pass --sdk")
    sdk = args.sdk.resolve()
    suffix = ".exe" if os.name == "nt" else ""
    ar = sdk / "devkitA64/bin" / f"aarch64-none-elf-ar{suffix}"
    font = args.debug_font.resolve()
    fonts = args.text_fonts.resolve()
    font_inputs = [font, *(fonts / f"font{i}.bin" for i in range(4))]
    for path in [ar, *font_inputs]:
        if not path.is_file():
            raise FileNotFoundError(path)
    if not args.cmake or not args.ninja:
        raise ValueError("CMake and Ninja must be on PATH or supplied explicitly")
    output.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, DEVKITPRO=sdk.as_posix(), DEVKITA64=(sdk / "devkitA64").as_posix(),
               SRHD_CMAKE=args.cmake, SRHD_NINJA=args.ninja)
    def run(*command):
        subprocess.run(list(map(str, command)), cwd=ROOT, env=env, check=True)

    rangers = output / "rangers"
    report = build_rangers(rangers, args.profile,
                           args.jobs, sdk, args.cmake, args.ninja)
    inputs = report["object_inputs"]
    object_list = (ROOT / inputs["response_file"]).read_text(encoding="utf-8").splitlines()
    sources = [Path(line.strip('"')) for line in object_list if line.strip()]
    # MatrixGame supplies the shared implementation of the package reader.
    objects = [path for path in sources if path.name != "package.o"]
    if (len(sources) - len(objects) != 1 or any(p.name == "program.o" for p in objects)
            or len({p.name for p in objects}) != len(objects)):
        raise ValueError("ambiguous integrated Rangers archive membership")
    archive = rangers / "librangers.a"
    response = rangers / "archive.rsp"
    response.write_text("\n".join(f'"{p.as_posix()}"' for p in objects) + "\n", encoding="utf-8")
    hashes = {p.relative_to(output).as_posix(): digest(p) for p in objects}
    stamp = rangers / "archive-inputs.json"
    previous = json.loads(stamp.read_text(encoding="utf-8")) if stamp.is_file() else {}
    if not archive.is_file() or previous != {"objects": hashes, "archive": digest(archive)}:
        pending = rangers / "librangers.pending.a"
        pending.unlink(missing_ok=True)
        run(ar, "rcs", pending, "@" + str(response))
        pending.replace(archive)
        stamp.write_text(json.dumps({"objects": hashes, "archive": digest(archive)}, indent=2) + "\n",
                         encoding="utf-8")

    engine = output / "engine"
    run(args.cmake, "-S", ROOT / "port/matrixgame/native-engine", "-B", engine, "-G", "Ninja",
        f"-DCMAKE_MAKE_PROGRAM={args.ninja}",
        f"-DCMAKE_TOOLCHAIN_FILE={ROOT / 'port/matrixgame/native-core/switch-toolchain.cmake'}",
        f"-DPython3_EXECUTABLE={sys.executable}",
        "-DMATRIXGAME_NORMALIZE_GENERATED_PATHS=ON",
        "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
        "-DCMAKE_BUILD_TYPE=" + ("Debug" if args.profile == "debug" else "RelWithDebInfo"),
        "-DBUILD_TESTING=OFF", "-DMATRIXGAME_BUILD_RANGERS_RUN=ON",
        "-DSRHD_SWITCH_PRODUCT=ON",
        f"-DMATRIXGAME_PRODUCT_VERSION={args.version}",
        f"-DMATRIXGAME_PRODUCT_GIT_SHA={report['build_git']}",
        f"-DMATRIXGAME_PRODUCT_DIRTY={int(report['build_dirty'])}",
        f"-DMATRIXGAME_PRODUCT_PROFILE={args.profile}",
        f"-DMATRIXGAME_DEBUG_FONT_ASSET={font}", f"-DMATRIXGAME_TEXT_FONT_ASSETS={fonts}",
        f"-DBRIDGE_RANGERS_HOST_ARCHIVE={archive}",
        f"-DBRIDGE_RANGERS_OKGF_ARCHIVE={ROOT / inputs['okgf_archive']}",
        f"-DBRIDGE_RANGERS_SOFTFLOAT_ARCHIVE={ROOT / inputs['softfloat_archive']}")
    run(args.cmake, "--build", engine, "--target", "matrixgame-integrated-app", "--parallel", args.jobs)
    elf = engine / "space-rangers-hd.elf"
    (output / "source-build.json").write_text(json.dumps({
        "elf": str(elf), "elf_sha256": digest(elf), "profile": args.profile,
        "version": args.version, "sdk": str(sdk),
        "git_sha": report["build_git"], "dirty": report["build_dirty"],
        "pinned_submodules": report["pinned_submodules"],
        "rangers_toolchain": report["toolchain"],
        "rangers_compile_flags_sha256": report["compile_fingerprint_sha256"],
        "rangers_archive_sha256": digest(archive),
        "okgf_archive_sha256": digest(ROOT / inputs["okgf_archive"]),
        "softfloat_archive_sha256": digest(ROOT / inputs["softfloat_archive"]),
        "rangers_report_sha256": digest(rangers / "build-report.json"),
        "rangers_source_preparation": report["source_preparation"],
        "rangers_runtime_source_preparation": report["runtime_source_preparation"],
        "rangers_runtime_headers": report["runtime_headers"],
        "okgf_source_preparation": report["okgf_source_preparation"],
        "matrixgame_source_preparation": json.loads((engine / "source-preparation.json").read_bytes()),
        "matrixlib_core_source_preparation": json.loads((engine / "core/source-preparation.json").read_bytes()),
        "matrixgame_compile_commands_sha256": digest(engine / "compile_commands.json"),
        "font_inputs": {str(path): digest(path) for path in font_inputs},
        "rangers_objects": len(objects), "rangers_report": str(rangers / "build-report.json"),
    }, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target", choices=("switch", "host", "windows"), default="switch")
    parser.add_argument("--profile", choices=("release", "debug", "benchmark"), default="release")
    parser.add_argument("--version", default="0.1.0-test")
    parser.add_argument("--build-dir", type=Path)
    parser.add_argument("--sdk", type=Path, default=default_sdk())
    parser.add_argument("--debug-font", type=Path)
    parser.add_argument("--text-fonts", type=Path)
    parser.add_argument("--source-build", type=Path, help="host: replay the source map of a Switch build")
    parser.add_argument("--rangers-patches-at", help="host: use the Rangers patches from a Git revision")
    parser.add_argument("--deps-root", type=Path, help="windows: prepared dependency directory")
    parser.add_argument("--cmake", default=shutil.which("cmake"))
    parser.add_argument("--ninja", default=shutil.which("ninja"))
    parser.add_argument("--jobs", type=int)
    args = parser.parse_args()
    if args.jobs is None:
        args.jobs = max(1, min(2 if args.target == "windows" else 6, os.cpu_count() or 1))
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    if not re.fullmatch(r"[A-Za-z0-9._-]{1,15}", args.version):
        parser.error("--version must be 1–15 ASCII version characters")
    if args.build_dir is None and args.target != "windows":
        args.build_dir = ROOT / "build" / args.target / args.profile
    if args.target == "windows":
        from hostview.battle import WINDOWS_DEPS
        from hostview.session import Unavailable
        from hostview.windows import WINDOWS_BUILD, build as build_windows

        if args.profile != "release" or args.source_build or args.rangers_patches_at:
            parser.error("windows requires the release profile and current sources")
        if args.jobs > 2:
            parser.error("windows supports at most two compile jobs")
        args.host_build = args.build_dir or WINDOWS_BUILD
        args.deps_root = args.deps_root or WINDOWS_DEPS
        try:
            sys.exit(build_windows(args))
        except (Unavailable, ValueError, subprocess.CalledProcessError) as error:
            parser.exit(2, f"{error}\n")
    elif args.target == "switch":
        if args.debug_font is None or args.text_fonts is None:
            parser.error("Switch requires --debug-font and --text-fonts")
        if args.source_build or args.rangers_patches_at:
            parser.error("--source-build and --rangers-patches-at are available for host only")
        build(args)
    else:
        if sys.platform != "linux" or args.profile == "benchmark":
            parser.error("host requires Linux or WSL with the release or debug profile")
        if not args.cmake:
            parser.error("host requires CMake on PATH or an explicit --cmake")
        profile = "optimized" if args.profile == "release" else "debug"
        if args.source_build and args.rangers_patches_at:
            parser.error("--rangers-patches-at cannot be combined with --source-build")
        selection = ("--source-build", str(args.source_build.resolve())) if args.source_build else ("--product",)
        if args.rangers_patches_at:
            selection += ("--rangers-patches-at", args.rangers_patches_at)
        sys.exit(subprocess.call([
            sys.executable, str(ROOT / "tools/host_game_build.py"),
            "--build-dir", str(args.build_dir.resolve()), "--profile", profile,
            "--jobs", str(args.jobs), "--cmake", args.cmake, *selection,
        ], cwd=ROOT))
