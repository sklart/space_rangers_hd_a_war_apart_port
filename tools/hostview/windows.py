"""Build the native Windows HostView campaign using the checked port sources."""
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys

from .input import publish
from .provenance import digest, fingerprint
from .session import BACKGROUND_WINDOW_POLICY, ROOT, Unavailable

WINDOWS_BUILD = ROOT / "build/hostview/windows"
RUNTIME_LIBRARIES = {
    "SDL2.dll": "deps/sdl2/SDL2-2.30.11/lib/x64/SDL2.dll",
    "D3DX9_43.dll": "deps/d3dx/build/native/release/bin/x64/D3DX9_43.dll",
}
BUILD_INPUTS = (*RUNTIME_LIBRARIES.values(),
                "deps/d3dx/build/native/include/d3dx9.h",
                "deps/d3dx/build/native/release/lib/x64/d3dx9.lib",
                "deps/sdl2/SDL2-2.30.11/include/SDL.h",
                "deps/sdl2/SDL2-2.30.11/lib/x64/SDL2.lib",
                "audio-libs/prefix/include/vorbis/vorbisfile.h",
                "audio-libs/prefix/lib/vorbisfile.lib", "audio-libs/prefix/lib/vorbis.lib",
                "audio-libs/prefix/lib/ogg.lib", "source-deps-retry/libpng-1.6.48/png.h",
                "image-libs/png/libpng16_static.lib", "source-deps/libjpeg-turbo-3.1.0/src/jpeglib.h",
                "image-libs/jpeg/jpeg-static.lib", "source-deps-retry/zlib-1.3.2/zlib.h",
                "image-libs/zlib/zs.lib")


def verify_x64(binary):
    with binary.open("rb") as stream:
        header = stream.read(64)
        if len(header) == 64 and header.startswith(b"MZ"):
            stream.seek(struct.unpack_from("<I", header, 60)[0])
            if stream.read(6) == b"PE\0\0" + struct.pack("<H", 0x8664):
                return
    raise ValueError(f"expected a Windows x64 executable: {binary}")


def build(args):
    if sys.platform != "win32":
        raise Unavailable("the Windows backend requires native Windows x64 and MSVC")
    output = args.host_build.resolve()
    if not output.is_relative_to((ROOT / "build").resolve()) or output == ROOT / "build":
        raise ValueError("use a dedicated repository build subdirectory")
    dependencies = args.deps_root.resolve()
    missing = [name for name in BUILD_INPUTS if not (dependencies / name).is_file()]
    if missing:
        raise Unavailable(f"incomplete --deps-root {dependencies}: {', '.join(missing)}")
    output.mkdir(parents=True, exist_ok=True)
    with (output / "build.lock").open("a+b") as lock:
        import msvcrt

        lock.seek(0)
        try:
            msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
        except OSError as error:
            raise Unavailable(f"a build is already using {output}") from error
        try:
            return build_locked(args, output, dependencies)
        finally:
            lock.seek(0)
            msvcrt.locking(lock.fileno(), msvcrt.LK_UNLCK, 1)


def build_locked(args, output, dependencies):
    def run(script, *arguments):
        subprocess.run([sys.executable, "-B", str(ROOT / "tools" / script), *map(str, arguments)],
                       cwd=ROOT, check=True, creationflags=subprocess.BELOW_NORMAL_PRIORITY_CLASS)

    submodules = {}
    for name in ("cpp", "matrixgame", "okgf"):
        path = f"upstream/{name}"
        pinned = subprocess.check_output(["git", "rev-parse", f"HEAD:{path}"], cwd=ROOT, text=True).strip()
        current = subprocess.check_output(["git", "-C", path, "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
        if pinned != current:
            raise ValueError(f"{path} requires {pinned}, found {current}")
        submodules[path] = current

    preparation = output / "source-plan"
    native = output / "native"
    okgf = output / "okgf"
    rangers = output / "rangers"
    linked = output / "linked"
    run("host_game_build.py", "--product", "--profile", "optimized", "--prepare-only", "--build-dir", preparation)
    plan_path = preparation / "source-plan.json"
    plan = json.loads(plan_path.read_bytes())
    campaign_source = preparation / "rangers/source-overlay/GR_Main.cpp"
    if b"if (srhd_awa::platform::runtime_platform::BackgroundWindow()) return;" not in campaign_source.read_bytes():
        raise ValueError("prepared Rangers source is missing the hidden window policy")
    build_options = ("--product", "--incremental", "--jobs", args.jobs, "--deps-root", dependencies)
    run("matrixgame_reference_native_run_build.py", "--output", native, *build_options)
    game_source = native / "prepared-engine/MatrixGame/src/MatrixGame.cpp"
    if b"p::ReadyWindow().RequiresWindowedPresentation()" not in game_source.read_bytes():
        raise ValueError("prepared MatrixGame source is missing the embedded window presentation policy")
    run("matrixgame_reference_okgf_build.py", "--output", okgf, *build_options)
    okgf_report = json.loads((okgf / "result.json").read_bytes())
    if okgf_report["source_preparation"] != plan["source_preparation"]["okgf"]:
        raise ValueError("Windows OKGF preparation differs from the checked source plan")
    run("matrixgame_reference_rangers_objects.py", "--jobs", args.jobs, "--output", rangers,
        "--source-plan", plan_path, "--matrixlib-source", native / "core/prepared-source",
        "--deps-root", dependencies)
    run("matrixgame_reference_frun_link.py", "--campaign", "--output", linked,
        "--engine", native, "--rangers", rangers, "--okgf", okgf / "okgf.lib", "--deps-root", dependencies)
    binary = linked / "rangers-hostview.exe"
    verify_x64(binary)
    libraries = {}
    for name, relative in RUNTIME_LIBRARIES.items():
        target = linked / name
        checksum = digest(dependencies / relative)
        if not target.is_file() or digest(target) != checksum:
            shutil.copyfile(dependencies / relative, target)
        libraries[name] = checksum
    rangers_report = json.loads((rangers / "result.json").read_bytes())
    link_report = json.loads((linked / "result.json").read_bytes())
    compiled_dependencies = {Path(path) for unit in rangers_report["compiled"] for path in unit["dependencies"]}
    compiled_dependencies.update(ROOT / unit["effective"] for unit in plan["units"])
    compiled_dependencies.update(ROOT / path for path in link_report["compiled_entry_sources_sha256"])
    compiled_dependencies.update((ROOT / "tools/hostview" / name
                                 for name in ("windows_campaign.hpp", "windows_battle_loop.hpp", "windows_battle_video.hpp")))
    build_report = {
        "target": "windows",
        "hostview_protocol": plan["hostview_protocol"],
        "background_window": BACKGROUND_WINDOW_POLICY,
        "binary": binary.relative_to(output).as_posix(),
        "binary_sha256": digest(binary),
        "git_head": plan["git_head"],
        "git_dirty": plan["git_dirty"],
        "pinned_submodules": submodules,
        "dependency_sha256": {name: digest(dependencies / name) for name in BUILD_INPUTS},
        "libraries": libraries,
        "source_preparation": {
            **plan["source_preparation"],
            "matrixgame": json.loads((native / "source-preparation.json").read_bytes()),
            "matrixlib": json.loads((native / "core/source-preparation.json").read_bytes()),
        },
        "compiled_sources_sha256": {**rangers_report["compiled_sources_sha256"],
                                     **link_report["compiled_entry_sources_sha256"]},
        "compiled_dependencies_sha256": {
            path.relative_to(ROOT).as_posix(): digest(path)
            for path in sorted(compiled_dependencies) if path.is_relative_to(ROOT)
        },
        "compile_flags": rangers_report["flags"],
        "hostview_header_sha256": {
            name: digest(ROOT / "port/switch/platform" / name)
            for name in ("hostview_sdl.hpp", "host_frame_capture.hpp")
        },
    }
    build_report["build_id"] = fingerprint(build_report)
    publish(output / "report.json", json.dumps(build_report, indent=2) + "\n")
    print(f"{binary}  Build ID {build_report['build_id']}", flush=True)
    return 0
