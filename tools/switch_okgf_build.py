"""Configure and build the no-TLS OKGF libraries for Switch."""

import json
import os
from pathlib import Path
import re


def build_okgf_archives(source: Path, build: Path, profile: str, *, repository: Path,
                        generated_root: Path, devkita64: Path, portlibs: Path,
                        cmake: str, ninja: str | None, native_ninja: bool, normalize_make_paths: bool,
                        render_path, native_tool_path, run, stamp_name: str) -> tuple[Path, Path]:
    library = build / "libokgf.a"
    softfloat = build / "vendor/softfloat/libokgf_softfloat.a"
    configuration = {
        "profile": "Release" if profile == "release" else "Debug",
        "c_flags": "-D_Thread_local= -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fno-strict-aliasing",
        "release_flags": "-O2 -g1 -DNDEBUG",
        "debug_flags": "-O0 -g1",
    }
    if native_ninja:
        configuration["generator"] = "Ninja"
        configuration["normalize_paths"] = True
    stamp = build / stamp_name
    expected = json.dumps(configuration, sort_keys=True, indent=2) + "\n"
    if (not library.is_file() or not softfloat.is_file() or not stamp.is_file()
            or stamp.read_text(encoding="utf-8") != expected):
        compiler_suffix = ".exe" if os.name == "nt" and native_ninja else ""
        command = [cmake, "-S", render_path(source),
                   "-B", render_path(build), "-G", "Ninja" if native_ninja else "Unix Makefiles",
                   "-DCMAKE_SYSTEM_NAME=Generic",
                   "-DCMAKE_C_COMPILER=" + render_path(devkita64 / "bin" / ("aarch64-none-elf-gcc" + compiler_suffix)),
                   "-DCMAKE_BUILD_TYPE=" + configuration["profile"],
                   "-DCMAKE_C_FLAGS=" + configuration["c_flags"],
                   "-DCMAKE_C_FLAGS_RELEASE=" + configuration["release_flags"],
                   "-DCMAKE_C_FLAGS_DEBUG=" + configuration["debug_flags"],
                   "-DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY",
                   "-DCMAKE_FIND_ROOT_PATH=" + render_path(portlibs),
                   "-DCMAKE_PREFIX_PATH=" + render_path(portlibs),
                   "-DOKGF_MATH_BACKEND=COMPATIBLE", "-DOKGF_PORTABLE_MATH=ON"]
        if native_ninja:
            command.extend((
                "-DCMAKE_PROJECT_INCLUDE=" + (repository / "cmake/NormalizeGeneratedPaths.cmake").as_posix(),
                "-DSRHD_GENERATED_PATH_ROOT=" + generated_root.as_posix(),
                "-DSRHD_GENERATED_PATH_LABEL=generated/rangers",
            ))
            if ninja:
                command.append("-DCMAKE_MAKE_PROGRAM=" + ninja)
        code, output = run(command)
        if code:
            raise RuntimeError("OKGF CMake configure failed: " + output)
        stamp.write_text(expected, encoding="utf-8")
    # Recheck archive freshness on every build so a changed disposable source
    # override cannot silently reuse an earlier OKGF library.
    # Native GCC emits drive paths in .d files; MSYS CMake treats them as
    # relative paths and writes invalid make rules containing an unescaped ':'.
    # Normalize the original depfiles and regenerate the derived cache, keeping
    # header dependency tracking intact on incremental builds.
    if normalize_make_paths:
        for depfile in build.rglob("*.obj.d"):
            original = depfile.read_text(encoding="utf-8")
            normalized = re.sub(r"(?<!\S)([A-Za-z]):/",
                                lambda m: "/" + m[1].lower() + "/", original)
            if normalized != original:
                depfile.write_text(normalized, encoding="utf-8")
        for generated_make in build.glob("**/CMakeFiles/*.dir/build.make"):
            (generated_make.parent / "compiler_depend.make").write_text(
                "# Regenerate from normalized GCC depfiles.\n", encoding="utf-8")
            (generated_make.parent / "compiler_depend.internal").unlink(missing_ok=True)
    code, output = run([cmake, "--build", render_path(build), "--parallel", "2"])
    if code:
        raise RuntimeError("OKGF ARM64 build failed: " + output)
    readelf = devkita64 / "bin" / ("aarch64-none-elf-readelf.exe" if os.name == "nt" else "aarch64-none-elf-readelf")
    code, symbols = run([str(readelf), "-sW", native_tool_path(library), native_tool_path(softfloat)])
    if code or any(" TLS " in line for line in symbols.splitlines()):
        raise RuntimeError("Switch OKGF libraries contain TLS symbols or could not be inspected")
    return library, softfloat
