"""Try the pinned full C++ game build without editing upstream/cpp."""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

from compile_cache import compile_object, dependency_paths, object_current
from runtime_compat_overrides import prepare_runtime_overlay
from okgf_rescale_override import prepare as prepare_fast_rescale_source

from switch_okgf_build import build_okgf_archives

ROOT = Path(__file__).resolve().parents[1]
SWITCH = ROOT / "port/switch"
GAME = ROOT / "upstream/cpp"
BUILD = SWITCH / "build/e2e-game"
REPORT = ROOT / "build/archive-switch/e2e-build-report.json"
DEVKITPRO = Path(os.getenv("DEVKITPRO", "C:/devkitPro"))
if os.name == "nt" and not DEVKITPRO.is_dir():
    DEVKITPRO = Path("C:/devkitPro")
DEVKITA64 = Path(os.getenv("DEVKITA64", str(DEVKITPRO / "devkitA64")))
PORTLIBS = Path(os.getenv("PORTLIBS", str(DEVKITPRO / "portlibs/switch")))
if os.name == "nt" and not DEVKITA64.is_dir():
    DEVKITA64 = DEVKITPRO / "devkitA64"
if os.name == "nt" and not PORTLIBS.is_dir():
    PORTLIBS = DEVKITPRO / "portlibs/switch"
CXX = DEVKITA64 / "bin" / ("aarch64-none-elf-g++.exe" if os.name == "nt" else "aarch64-none-elf-g++")
MSYS = sys.platform.startswith(("cygwin", "msys"))


def native_path(path: Path) -> str:
    if MSYS:
        return subprocess.check_output(["cygpath", "-w", str(path)], text=True).strip().replace("\\", "/")
    return str(path)


def python_path(path: Path) -> str:
    # MSYS Python consumes POSIX paths; native devkitPro tools consume Win32
    # paths. Passing cygpath -w to sys.executable treats D: as a relative name.
    return str(path)


def cmake_path(path: Path) -> str:
    if os.name == "nt":
        return subprocess.check_output(["cygpath", "-u", str(path)], text=True).strip()
    return str(path)


def save(report: dict) -> None:
    REPORT.parent.mkdir(parents=True, exist_ok=True)
    REPORT.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


def run(command: list[str]) -> tuple[int, str]:
    env = os.environ.copy()
    env["DEVKITPRO"] = native_path(DEVKITPRO).replace("\\", "/")
    result = subprocess.run(command, cwd=ROOT, env=env, capture_output=True, text=True)
    return result.returncode, (result.stdout + result.stderr).strip()


def prepare_patched_sources() -> dict[str, Path]:
    """Apply existing portability patches only inside a disposable build tree."""
    patch_root = BUILD / "patched-upstream"
    (patch_root / "src").mkdir(parents=True, exist_ok=True)
    names = ("GR_Main.cpp", "EC_BlockPar.cpp", "EC_Data.cpp")
    patches = ("gr_main_portable.patch", "gr_main_zlib_portable.patch",
               "dat_zlib_guard.patch")
    stamp = patch_root / "patch-inputs.json"
    inputs = {str(path.relative_to(ROOT)): hashlib.sha256(path.read_bytes()).hexdigest()
              for path in [*(GAME / "src" / name for name in names),
                           *(SWITCH / "platform" / name for name in patches)]}
    expected = json.dumps(inputs, sort_keys=True, indent=2) + "\n"
    if (stamp.is_file() and stamp.read_text(encoding="utf-8") == expected and
            all((patch_root / "src" / name).is_file() for name in names)):
        return {name: patch_root / "src" / name for name in names}
    for name in names:
        shutil.copyfile(GAME / "src" / name, patch_root / "src" / name)
    native_git = Path("C:/Program Files/Git/cmd/git.exe")
    git = str(native_git) if native_git.is_file() else "git"
    for patch in patches:
        command = [git, "apply",
                   "--directory=" + patch_root.relative_to(ROOT).as_posix(),
                   "--ignore-space-change",
                   native_path(SWITCH / "platform" / patch)]
        code, output = run(command)
        if code:
            raise RuntimeError(f"disposable upstream patch failed: {patch}: {output}")
    if "portable user root is unavailable" not in (patch_root / "src/GR_Main.cpp").read_text(encoding="utf-8"):
        raise RuntimeError("disposable GR_Main portability patch was not applied")
    stamp.write_text(expected, encoding="utf-8")
    return {name: patch_root / "src" / name for name in names}


def build_okgf(fast_rescale: bool = False, profile: str = "release",
               native_ninja: bool = False) -> tuple[Path, Path]:
    """Build the existing no-TLS Switch OKGF backend in the disposable tree."""
    build = BUILD / ("okgf-fast24-no-tls" if fast_rescale else "okgf-no-tls")
    source = (prepare_fast_rescale_source(ROOT / "upstream/okgf",
              BUILD / "okgf-fast24-source") if fast_rescale else ROOT / "upstream/okgf")
    return build_okgf_archives(
        source, build, profile, repository=ROOT, generated_root=BUILD,
        devkita64=DEVKITA64, portlibs=PORTLIBS,
        cmake=os.environ.get("SRHD_CMAKE", "cmake") if native_ninja else "cmake",
        ninja=os.environ.get("SRHD_NINJA"), native_ninja=native_ninja,
        normalize_make_paths=not native_ninja and (MSYS or os.name == "nt"),
        render_path=native_path if native_ninja else cmake_path,
        native_tool_path=native_path, run=run, stamp_name="e2e-configuration.json",
    )


def main() -> int:
    global BUILD, REPORT
    parser = argparse.ArgumentParser()
    parser.add_argument("--profile", choices=("debug", "release"), default="release")
    parser.add_argument("--performance-diagnostics", action="store_true",
                        help="separate E2E-5.15 async performance build; no clock changes")
    parser.add_argument("--e2e3-trace", action=argparse.BooleanOptionalAction,
                        default=True, help="log E2E-3 state changes without per-frame output")
    variants = parser.add_mutually_exclusive_group()
    variants.add_argument("--experimental-quicksave", action="store_true",
                        help="build isolated E2E-4 recoverable quicksave experiment")
    variants.add_argument("--experimental-audio-on", action="store_true",
                          help="build isolated E2E-4 SDL2 game-audio experiment")
    variants.add_argument("--experimental-e2e4-combined", action="store_true",
                          help="build one isolated quicksave, Audio ON, and script-width experiment")
    parser.add_argument("--enable-experimental-saves", action="store_true",
                        help="explicit combined save-test profile (RSG64/v168; hardware pending)")
    parser.add_argument("--preflight-only", action="store_true",
                        help="generate effective sources and check manifests before compilation")
    parser.add_argument("--link-only", action="store_true",
                        help="compile, link and audit ELF without packaging a runnable NRO")
    parser.add_argument("--build-dir", type=Path,
                        help="independent workspace build directory for generated files and objects")
    parser.add_argument("--objects-only", action="store_true",
                        help="build the original game objects for the integrated link")
    parser.add_argument("--jobs", type=int, default=1, help="parallel object compilations")
    parser.add_argument("--product", action="store_true",
                        help="build Rangers objects for the integrated Switch application")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    if args.product:
        if (args.experimental_quicksave or args.experimental_audio_on or args.performance_diagnostics
                or not args.build_dir or args.link_only):
            parser.error("--product requires an explicit build directory and its own configuration")
        from build_switch_rangers import build_rangers
        build_rangers(args.build_dir, args.profile, args.jobs, DEVKITPRO,
                      os.environ.get("SRHD_CMAKE", "cmake"), os.environ.get("SRHD_NINJA"),
                      preflight_only=args.preflight_only)
        return 0
    if args.objects_only and (not args.build_dir or args.link_only):
        parser.error("the object build requires an explicit --build-dir and selects its own output")
    from source_compat_overrides import FUNCTIONS, generated_source
    from audio_runtime_overrides import AUDIO_ON_FUNCTIONS
    from script_width_overrides import prepare_script_source_overlay
    from ui_pointer_width_overrides import apply as apply_ui_width_overrides
    from gamesettings_cache_trace import apply as apply_cachegi_trace
    if args.enable_experimental_saves and not args.experimental_e2e4_combined:
        parser.error("--enable-experimental-saves requires --experimental-e2e4-combined")
    if args.experimental_e2e4_combined:
        BUILD = SWITCH / "build/e2e-game-combined-experiment"
        REPORT = ROOT / "build/archive-switch/e2e4-combined-build-report.json"
        if args.enable_experimental_saves:
            BUILD = SWITCH / "build/e2e-game-save-test"
            REPORT = ROOT / "build/archive-switch/e2e4-save-test-build-report.json"
    elif args.experimental_quicksave:
        BUILD = SWITCH / "build/e2e-game-quicksave-experiment"
        REPORT = ROOT / "build/archive-switch/e2e4-quicksave-build-report.json"
    elif args.experimental_audio_on:
        BUILD = SWITCH / "build/e2e-game-audio-experiment"
        REPORT = ROOT / "build/archive-switch/e2e4-audio-build-report.json"
    if args.preflight_only:
        REPORT = BUILD / "preflight-report.json"
    if args.experimental_e2e4_combined:
        args.experimental_quicksave = True
        args.experimental_audio_on = True
    script_width_enabled = args.experimental_e2e4_combined
    if args.performance_diagnostics:
        if not args.enable_experimental_saves or args.e2e3_trace:
            parser.error("performance diagnostics requires Save ON combined and --no-e2e3-trace")
        BUILD = SWITCH / "build/e2e-game-perf515"
        REPORT = BUILD / "build-report.json"
    if args.build_dir:
        output = args.build_dir.resolve()
        build_root = (ROOT / "build").resolve()
        if output == build_root or not output.is_relative_to(build_root):
            parser.error("--build-dir must be a dedicated subdirectory of the repository build directory")
        BUILD = output
        REPORT = BUILD / ("preflight-report.json" if args.preflight_only else "build-report.json")
    from prepare_rangers_sources import PORTABLE_REPLACEMENTS, original_units
    sources = original_units(GAME, include_entrypoint=True)
    report = {
        "target": "switch-e2e-game",
        "build_profile": args.profile,
        "performance_diagnostics": args.performance_diagnostics,
        "e2e3_trace": args.e2e3_trace,
        "experimental_quicksave": args.experimental_quicksave,
        "experimental_audio_on": args.experimental_audio_on,
        "experimental_script_width": script_width_enabled,
        "experimental_e2e4_combined": args.experimental_e2e4_combined,
        "save_mode": "experimental" if args.enable_experimental_saves else
                     "disabled" if args.experimental_e2e4_combined else "legacy",
        "save_format": "RSG64/v168" if script_width_enabled else "RSG/v167",
        "hardware_save_gate": "HARDWARE PENDING",
        "upstream_pin": "57fa689c630193a66fdea6ca4c79a188814991cd",
        "upstream_source_files_total": len(sources),
        "compiled": 0,
        "excluded": [],
        "excluded_required": 0,
        "link_objects": 0,
        "undefined_symbols": None,
        "elf": None,
        "required_game_symbols": {},
        "windows_only_apis_encountered": [],
        "portable_implementations_used": [],
        "optional_stubs": [
            "Windows single-instance OpenEvent lookup (CreateEvent uses real portable events)",
            "HKLM AVI registry write",
            "Wine detection",
            "Steam DLL, initialization, callback thread, shutdown",
            "MMSystem timer-resolution request",
            "DirectSound device enumeration and WinMM audio timers (Audio OFF only)",
            "Windows thread priority is recorded but OS scheduling priority is unchanged",
            "COM apartment cleanup",
            "GetModuleFileNameA branch (entrypoint sets game working directory)",
        ],
        "required_stubs": [],
        "arm64_link": "NOT REACHED",
        "first_failure": None,
    }
    native_git = Path("C:/Program Files/Git/cmd/git.exe")
    git = str(native_git) if native_git.is_file() else "git"
    code, build_git = run([git, "rev-parse", "HEAD"])
    if code or len(build_git) != 40:
        report["first_failure"] = {"phase": "build provenance", "exact_error": build_git}
        save(report)
        print(f"E2E build provenance failed: {build_git}", file=sys.stderr)
        return 1
    report["build_git"] = build_git
    # User saves are runtime inputs, never build sources. Preserve them and
    # exclude only this directory from the source cleanliness stamp.
    code, status = run([git, "status", "--porcelain", "--untracked-files=all",
                        "--", ".", ":(exclude)saves/"])
    if code:
        report["first_failure"] = {"phase": "build provenance", "exact_error": status}
        save(report)
        print(f"E2E build status failed: {status}", file=sys.stderr)
        return 1
    dirty_sources = [line for line in status.splitlines()
                     if not line.endswith(" e2e-build-report.json")]
    report["build_dirty"] = bool(dirty_sources)
    build_id = build_git[:7] + ("-dirty" if dirty_sources else "")
    report["source_overrides"] = sorted([*FUNCTIONS, "Rangers.cpp", "Globals.cpp",
                                          "GI_MessageLoop.cpp", "GI_Edit.cpp", "GR_Main.cpp", "GR_GraphBuf.cpp",
                                          "aSaveLoad.cpp", "aScript.cpp", "fAbout.cpp", "EC_Buf.cpp", "EC_CacheBuf.cpp", "EC_Mem.cpp", "EC_File.cpp", "ab_WorldLine.cpp", "fIntroduction.cpp", "program.cpp"])
    if args.experimental_audio_on:
        report["source_overrides"] = sorted(set(report["source_overrides"]) |
                                            set(AUDIO_ON_FUNCTIONS))
    if args.experimental_e2e4_combined:
        report["source_overrides"] = sorted(set(report["source_overrides"]) |
                                            {"fHangar.cpp", "fRuinsTalk.cpp", "fTalk.cpp",
                                             "GI_GAI.cpp", "EC_Data.cpp"})
        report["okgf_fast_rescale_24"] = True
    # These were created for the old diagnostic slice. They define symbols
    # already present in the complete original units and cannot be linked
    # alongside them; their replacement behavior must move behind original APIs.
    diagnostic_shims = {
        "runtime_failure_hooks_portable.cpp",
        "runtime_time.cpp", "sysutils_imports_portable.cpp",
        "windows_imports_portable.cpp",
    }
    report["diagnostic_shims_not_linked"] = sorted(diagnostic_shims)
    replaced_upstream = PORTABLE_REPLACEMENTS
    for name, expected in (("cpp", "57fa689c630193a66fdea6ca4c79a188814991cd"),
                           ("okgf", "c01aa7a168a6f1772541501074b7bba1b96550ef")):
        submodule = ROOT / "upstream" / name
        code, actual = run([git, "-C", native_path(submodule), "rev-parse", "HEAD"])
        dirty_code, dirty = run([git, "-C", native_path(submodule), "status", "--porcelain"])
        if code or dirty_code or actual != expected or dirty:
            report["first_failure"] = {"phase": "preflight upstream pin",
                "exact_error": f"{name}: expected {expected}, actual {actual}, dirty={dirty}"}
            save(report)
            return 1
    tool_suffix = ".exe" if os.name == "nt" else ""
    required_toolchain = (CXX, DEVKITPRO / "tools/bin" / ("nacptool" + tool_suffix),
                          DEVKITPRO / "tools/bin" / ("elf2nro" + tool_suffix),
                          DEVKITPRO / "libnx/include/switch.h",
                          PORTLIBS / "include/SDL2/SDL.h",
                          PORTLIBS / "lib/libSDL2.a")
    missing_toolchain = [str(path) for path in required_toolchain if not path.is_file()]
    if missing_toolchain:
        report["first_failure"] = {"phase": "preflight toolchain",
                                   "exact_error": "missing: " + ", ".join(missing_toolchain)}
        save(report)
        print(f"E2E toolchain missing: {missing_toolchain}", file=sys.stderr)
        return 1
    patched_sources = prepare_patched_sources()
    script_source_root = (prepare_script_source_overlay(GAME / "src", BUILD / "source-overlay")
                          if script_width_enabled else None)
    runtime_overlay = BUILD / "runtime-overlay"
    prepare_runtime_overlay(GAME / "runtime", runtime_overlay)
    code, output = run([sys.executable,
                        python_path(ROOT / "tools/audit_win32_surface.py"), "--check"])
    if code:
        report["first_failure"] = {"phase": "Win32 source inventory", "exact_error": output}
        save(report)
        return 1
    manifest_path = ROOT / ("docs/archive/integration/fixtures/win32-effective-save-test-import-manifest.json"
                            if args.enable_experimental_saves else
                            "docs/archive/integration/fixtures/win32-effective-combined-import-manifest.json"
                            if args.experimental_e2e4_combined
                            else "docs/archive/integration/fixtures/win32-effective-import-manifest.json")
    if args.performance_diagnostics:
        manifest_path = BUILD / "effective-import-manifest.json"
    generate_manifest = bool(args.performance_diagnostics and args.build_dir)
    if generate_manifest and not manifest_path.exists():
        # Seed the constants in the standalone entry point. Regenerate and
        # verify the actual import graph after writing the effective sources.
        manifest_path = ROOT / "docs/archive/integration/fixtures/win32-effective-save-test-import-manifest.json"
    if not manifest_path.is_file():
        report["first_failure"] = {"phase": "Win32 manifest stamp",
                                   "exact_error": "effective manifest is missing"}
        save(report)
        return 1
    manifest_bytes = manifest_path.read_bytes()
    manifest = json.loads(manifest_bytes)
    counts = manifest["classification_counts"]
    manifest_stamp = {
        "sha256": hashlib.sha256(manifest_bytes).hexdigest().upper(),
        "portable": counts.get("PORTABLE", 0),
        "optional": counts.get("OPTIONAL_DISABLED", 0),
        "unknown": counts.get("UNKNOWN", 0),
    }
    code, output = run([sys.executable,
                        python_path(ROOT / "tools/generate_okgf_compat_exports.py")])
    if code:
        report["first_failure"] = {"phase": "OKGF export table", "exact_error": output}
        save(report)
        return 1
    report["source_overrides"] += sorted(patched_sources)
    if script_source_root:
        report["source_overrides"] = sorted(set(report["source_overrides"]) |
                                            {"aScriptFun.cpp", "types/aScript.hpp",
                                             "EC_Expression.cpp", "types/EC_Expression.hpp"})
    # Generate the exact sources first. The Win32 manifest must be checked
    # against these files before the expensive ARM64 compile/link loop.
    effective_sources: dict[Path, Path] = {}
    source_map: dict[str, str] = {}
    for source in sources:
        effective_source = patched_sources.get(source.name,
            script_source_root / source.name if script_source_root and source.parent == GAME / "src"
            else source)
        compile_source = generated_source(effective_source,
                                          BUILD / "generated" / source.name,
                                          build_id, manifest_stamp,
                                          audio_on=args.experimental_audio_on,
                                          e2e5_profile=args.experimental_e2e4_combined,
                                          script_width=script_width_enabled)
        if script_source_root and source.parent == GAME / "src":
            current = compile_source.read_text(encoding="utf-8")
            repaired = apply_ui_width_overrides(source.name, current)
            if args.experimental_e2e4_combined and source.name == "EC_CacheGI.cpp":
                repaired = apply_cachegi_trace(repaired)
            if repaired != current:
                ui_source = BUILD / "generated-ui" / source.name
                ui_source.parent.mkdir(parents=True, exist_ok=True)
                if not ui_source.is_file() or ui_source.read_text(encoding="utf-8") != repaired:
                    ui_source.write_text(repaired, encoding="utf-8")
                compile_source = ui_source
        if args.performance_diagnostics:
            if args.objects_only:
                from rangers_integrated_sources import instrument_integrated_unit as apply_perf
            else:
                from rangers_performance_overrides import apply as apply_perf
            before = compile_source.read_text(encoding="utf-8")
            observed = apply_perf(source.name, before)
            if observed != before:
                target = BUILD / "generated-perf" / source.name
                target.parent.mkdir(parents=True,exist_ok=True)
                if not target.is_file() or target.read_text(encoding="utf-8") != observed:
                    target.write_text(observed,encoding="utf-8")
                compile_source=target
        if args.objects_only:
            from rangers_integrated_sources import apply as integrate
            previous = compile_source.read_text(encoding="utf-8")
            integrated = integrate(source.name, previous)
            if integrated != previous:
                target = BUILD / "integrated" / source.name
                target.parent.mkdir(parents=True, exist_ok=True)
                if not target.is_file() or target.read_text(encoding="utf-8") != integrated:
                    target.write_text(integrated, encoding="utf-8")
                compile_source = target
        effective_sources[source] = compile_source
        source_map[source.relative_to(ROOT).as_posix()] = compile_source.relative_to(ROOT).as_posix()
    map_path = BUILD / "effective-source-map.json"
    if (len(sources) != 298 or len(source_map) != len(sources) or
            len(set(source_map.values())) != len(sources)):
        report["first_failure"] = {"phase": "preflight build graph",
                                   "exact_error": "effective source graph is incomplete or ambiguous"}
        save(report)
        return 1
    map_path.write_text(json.dumps(source_map, sort_keys=True, indent=2) + "\n", encoding="utf-8")
    if generate_manifest:
        manifest_path = BUILD / "effective-import-manifest.json"
    audit_command = [sys.executable, python_path(ROOT / "tools/audit_win32_surface.py"),
                     "--effective", "--build-root", python_path(BUILD),
                     "--manifest", python_path(manifest_path)]
    audit_command.append("--check")
    if generate_manifest:
        code, audit_output = run(audit_command[:-1])
        if not code:
            manifest_bytes = manifest_path.read_bytes()
            counts = json.loads(manifest_bytes)["classification_counts"]
            manifest_stamp = {
                "sha256": hashlib.sha256(manifest_bytes).hexdigest().upper(),
                "portable": counts.get("PORTABLE", 0),
                "optional": counts.get("OPTIONAL_DISABLED", 0),
                "unknown": counts.get("UNKNOWN", 0),
            }
            program = GAME / "src/program.cpp"
            source = generated_source(patched_sources.get(program.name, script_source_root / program.name),
                                      BUILD / "generated" / program.name, build_id, manifest_stamp,
                                      audio_on=args.experimental_audio_on,
                                      e2e5_profile=args.experimental_e2e4_combined,
                                      script_width=script_width_enabled)
            final = apply_perf(program.name, source.read_text(encoding="utf-8"))
            program_output = effective_sources[program]
            if program_output.read_text(encoding="utf-8") != final:
                program_output.write_text(final, encoding="utf-8")
        elif code:
            report["first_failure"] = {"phase": "generate Win32 effective manifest", "exact_error": audit_output}
            save(report)
            print(audit_output, file=sys.stderr)
            return 1
    code, audit_output = run(audit_command)
    if code:
        report["first_failure"] = {"phase": "preflight Win32 effective manifest",
                                   "exact_error": audit_output}
        save(report)
        print(f"E2E preflight failed: {audit_output}", file=sys.stderr)
        return 1
    if args.experimental_e2e4_combined:
        try:
            prepare_fast_rescale_source(ROOT / "upstream/okgf", BUILD / "okgf-fast24-source")
        except (OSError, RuntimeError, ValueError, subprocess.CalledProcessError) as failure:
            detail = (failure.stderr or "").strip() if isinstance(failure, subprocess.CalledProcessError) else ""
            report["first_failure"] = {"phase": "preflight OKGF override",
                                       "exact_error": detail or str(failure)}
            save(report)
            print(detail or str(failure), file=sys.stderr)
            return 1
        report["okgf_fast_rescale_source"] = "PASS"
    report["preflight"] = "PASS"
    if args.preflight_only:
        save(report)
        print(f"E2E preflight PASS: {manifest_path.name}")
        return 0
    flags = ["-std=gnu++20", "-D__SWITCH__", "-march=armv8-a+crc+crypto",
             "-mtune=cortex-a57", "-mtp=soft", "-fPIE",
             "-ffunction-sections", "-fdata-sections", "-g1"]
    if args.profile == "release":
        flags += ["-O2", "-fno-strict-aliasing", "-DE2E_DIAGNOSTICS=0"]
    else:
        flags += ["-O0", "-DE2E_DIAGNOSTICS=1"]
    flags += ["-DSRHD_STAGE_TRACE=" + str(int(args.e2e3_trace))]
    if args.performance_diagnostics:
        flags += ["-DSRHD_PERFORMANCE_DIAGNOSTICS=1"]
    if args.experimental_quicksave:
        flags += ["-DSRHD_QUICKSAVE=1"]
    if args.experimental_e2e4_combined and not args.enable_experimental_saves:
        flags += ["-DE2E5_DISABLE_DISK_SAVE=1"]
    if args.experimental_audio_on:
        flags += ["-DSRHD_GAME_AUDIO=1"]
    include_roots = [DEVKITPRO / "libnx/include", PORTLIBS / "include",
                     runtime_overlay, SWITCH / "platform"]
    if script_source_root:
        include_roots.append(script_source_root)
    include_roots += [GAME / "src", GAME / "runtime", ROOT / "upstream/okgf/include"]
    flags += ["-I" + str(p) for p in include_roots]
    flags = [flag if not flag.startswith("-I") else "-I" + native_path(Path(flag[2:])) for flag in flags]
    if args.objects_only:
        for path in dict.fromkeys((native_path(BUILD), BUILD.as_posix())):
            flags.append("-ffile-prefix-map=" + path + "=generated/rangers")
    compiler_code, compiler_version = run([str(CXX), "--version"])
    if compiler_code:
        report["first_failure"] = {"phase": "toolchain", "exact_error": compiler_version}
        save(report)
        return 1
    fingerprints = {
        "compiler": str(CXX.resolve()),
        "compiler_version": compiler_version.splitlines()[0],
        "flags": flags,
        # Generated source content and actual included headers are checked per
        # object below.  A change in one override no longer invalidates 298
        # unrelated original translation units.
    }
    flags_stamp = BUILD / "compile-flags.txt"
    rendered_flags = json.dumps(fingerprints, sort_keys=True, indent=2) + "\n"
    if not flags_stamp.exists() or flags_stamp.read_text(encoding="utf-8") != rendered_flags:
        flags_stamp.write_text(rendered_flags, encoding="utf-8")
    report["hardware_save_writes"] = "-DE2E5_DISABLE_DISK_SAVE=1" not in flags
    def package_version(name):
        # devkitPro distributes component versions through its package database;
        # installations normally have no libnx/VERSION or devkitA64/VERSION.
        pacman = shutil.which("dkp-pacman") or shutil.which("pacman")
        if not pacman and os.name == "nt":
            candidate = DEVKITPRO / "msys2/usr/bin/pacman.exe"
            if candidate.is_file():
                pacman = str(candidate)
        if pacman:
            version_code, version = run([pacman, "-Q", name])
            if not version_code:
                return version.strip()
        return "UNKNOWN"
    report["toolchain"] = {
        "compiler": compiler_version.splitlines()[0],
        "devkitA64": package_version("devkitA64"),
        "libnx": package_version("libnx"),
        "flags": [flag for flag in flags if not flag.startswith("-I")],
    }
    report["pinned_submodules"] = {}
    for name in ("cpp", "okgf", "matrixgame"):
        code, revision = run([git, "-C", str(ROOT / "upstream" / name), "rev-parse", "HEAD"])
        if code or len(revision) != 40:
            report["first_failure"] = {"phase": "submodule provenance", "exact_error": name}
            save(report)
            return 1
        pin_code, pin = run([git, "rev-parse", "HEAD:upstream/" + name])
        status_code, state = run([git, "-C", str(ROOT / "upstream" / name), "status", "--porcelain"])
        if pin_code or status_code or revision != pin or state:
            report["first_failure"] = {"phase": "submodule provenance", "exact_error": "dirty or unpinned " + name}
            save(report)
            return 1
        report["pinned_submodules"][name] = revision
    report["game_compile_optimization"] = ("-O2 -fno-strict-aliasing" if args.profile == "release" else "-O0")
    report["compile_fingerprint_sha256"] = hashlib.sha256(rendered_flags.encode()).hexdigest().upper()
    objects: list[Path] = []
    reused_objects = 0
    compiled_objects = 0
    platform_sources = sorted((SWITCH / "platform").glob("*.cpp"))
    if not args.experimental_quicksave:
        platform_sources = [source for source in platform_sources
                            if source.name != "quicksave_transaction.cpp"]
    if not args.experimental_audio_on:
        platform_sources = [source for source in platform_sources
                            if source.name != "rangers_audio_bridge.cpp"]
    def compile_unit(source):
        category = "upstream" if source in sources else "platform"
        if category == "platform" and source.name in diagnostic_shims:
            return None
        obj = BUILD / category / (source.stem + ".o")
        obj.parent.mkdir(parents=True, exist_ok=True)
        compile_source = effective_sources[source] if category == "upstream" else source
        depfile = obj.with_suffix(".d")
        if object_current(obj, depfile, [compile_source], flags_stamp):
            code, output = 0, ""
            reused = True
        else:
            def invoke(command):
                result, message = run(command)
                if result:
                    raise RuntimeError(message)

            try:
                compile_object(str(CXX), flags, compile_source, obj, invoke, native_path)
                code, output = 0, ""
            except (OSError, RuntimeError) as error:
                code, output = 1, str(error)
            reused = False
        return source, category, obj, reused, code, output

    pool = ThreadPoolExecutor(max_workers=args.jobs)
    try:
        results = list(pool.map(compile_unit, sources + platform_sources))
    finally:
        pool.shutdown()
    for result in results:
        if result is None:
            continue
        source, category, obj, reused, code, output = result
        reused_objects += reused
        compiled_objects += not reused
        if code:
            report["first_failure"] = {
                "phase": "compiler", "file": source.relative_to(ROOT).as_posix(),
                "exact_error": output,
            }
            save(report)
            print(f"E2E compiler failure in {source.relative_to(ROOT)}:\n{output}", file=sys.stderr)
            return 1
        if category == "upstream" and source.name in replaced_upstream:
            report["excluded"].append({"file": source.relative_to(ROOT).as_posix(),
                                       "reason": replaced_upstream[source.name]})
        else:
            objects.append(obj)
        if category == "upstream":
            report["compiled"] += 1
    report["link_objects"] = len(objects)
    report["compiled_objects_this_run"] = compiled_objects
    report["reused_objects_this_run"] = reused_objects
    report["portable_implementations_used"] = [
        obj.stem for obj in objects if obj.parent.name == "platform"
    ]
    try:
        okgf_library, okgf_softfloat = build_okgf(args.experimental_e2e4_combined, args.profile,
                                                  native_ninja=args.objects_only)
    except RuntimeError as error:
        report["first_failure"] = {"phase": "OKGF ARM64 build", "exact_error": str(error)}
        save(report)
        print(error, file=sys.stderr)
        return 1
    report["portable_implementations_used"].append("okgf_no_tls")
    report["okgf_configuration"] = json.loads(
        (okgf_library.parent / "e2e-configuration.json").read_text(encoding="utf-8"))
    artifact_stem = ("SpaceRangersHDAWarApart-save-test-v168" if args.enable_experimental_saves
                     else "SpaceRangersHDAWarApartE2E4Combined" if args.experimental_e2e4_combined
                     else "SpaceRangersHDAWarApartE2EAudioON" if args.experimental_audio_on
                     else "SpaceRangersHDAWarApartE2E")
    if args.performance_diagnostics:
        artifact_stem = "SpaceRangersHD-perf515-v168"
    elf = BUILD / f"{artifact_stem}.elf"
    response_file = BUILD / "link-objects.rsp"
    if args.objects_only:
        response_file.write_text("\n".join(f'"{obj.as_posix()}"' for obj in objects) + "\n",
                                 encoding="utf-8")
        report["packaging"] = "SKIPPED (objects only)"
        report["object_inputs"] = {
            "response_file": response_file.relative_to(ROOT).as_posix(),
            "effective_source_map": map_path.relative_to(ROOT).as_posix(),
            "okgf_archive": okgf_library.relative_to(ROOT).as_posix(),
            "softfloat_archive": okgf_softfloat.relative_to(ROOT).as_posix(),
        }
        report["effective_sources_sha256"] = {
            original: hashlib.sha256((ROOT / path).read_bytes()).hexdigest()
            for original, path in source_map.items()
        }
        report["effective_source_map_sha256"] = hashlib.sha256(map_path.read_bytes()).hexdigest()
        report["effective_overlay_headers_sha256"] = {
            path.relative_to(BUILD).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
            for overlay in (script_source_root, runtime_overlay) if overlay is not None
            for path in sorted(overlay.rglob("*")) if path.is_file() and path.suffix in {".h", ".hpp"}
        }
        save(report)
        print(f"Compiled {compiled_objects} objects, reused {reused_objects}; integrated link inputs ready")
        return 0
    response_file.write_text("\n".join('"' + native_path(obj) + '"' for obj in objects) + "\n", encoding="utf-8")
    code, output = run([str(CXX), "@" + native_path(response_file),
        "-specs=" + native_path(DEVKITPRO / "libnx/switch.specs"),
        "-march=armv8-a+crc+crypto", "-mtp=soft", "-fPIE",
        "-Wl,--gc-sections", "-L" + native_path(DEVKITPRO / "libnx/lib"),
        "-L" + native_path(PORTLIBS / "lib"),
        native_path(okgf_library), native_path(okgf_softfloat),
        "-lpng", "-lz", "-ljpeg", "-lvorbisfile", "-lvorbis", "-logg",
        "-lm", "-lSDL2", "-lEGL",
        "-lglapi", "-ldrm_nouveau", "-lnx", "-lpthread", "-o", native_path(elf)])
    if code:
        report["first_failure"] = {"phase": "linker", "exact_error": output}
        report["arm64_link"] = "FAIL"
        save(report)
        print(f"E2E ARM64 linker failure:\n{output}", file=sys.stderr)
        return 1
    report["arm64_link"] = "PASS"
    report["undefined_symbols"] = 0
    readelf = DEVKITA64 / "bin" / ("aarch64-none-elf-readelf.exe" if os.name == "nt" else "aarch64-none-elf-readelf")
    code, elf_header = run([str(readelf), "-h", native_path(elf)])
    if code or "ELF64" not in elf_header or "AArch64" not in elf_header:
        report["first_failure"] = {"phase": "ELF audit", "exact_error": elf_header}
        save(report)
        return 1
    report["elf"] = "ELF64 AArch64 PIE"
    nm = DEVKITA64 / "bin" / ("aarch64-none-elf-nm.exe" if os.name == "nt" else "aarch64-none-elf-nm")
    code, symbols = run([str(nm), "-C", native_path(elf)])
    required = ("Rangers::ProgramMain()", "Globals::RunMainScreenStateLoop()")
    report["required_game_symbols"] = {name: name in symbols for name in required}
    if code or not all(report["required_game_symbols"].values()):
        report["first_failure"] = {"phase": "game symbol audit", "exact_error":
                                   f"required original game symbols missing: {report['required_game_symbols']}"}
        save(report)
        return 1
    code, audit_output = run(audit_command)
    if manifest_path.is_file():
        manifest_bytes = manifest_path.read_bytes()
        manifest = json.loads(manifest_bytes)
        report["win32_surface"] = {
            "manifest_sha256": hashlib.sha256(manifest_bytes).hexdigest().upper(),
            "imports": len(manifest["imports"]),
            "dynamic_calls": len(manifest["dynamic_calls"]),
            "classifications": manifest["classification_counts"],
            "startup_unimplemented": manifest["startup_unimplemented"],
        }
        if report["win32_surface"]["manifest_sha256"] != manifest_stamp["sha256"]:
            code = 1
            audit_output += "\nmanifest changed after startup stamp generation"
    if code:
        report["first_failure"] = {"phase": "Win32 compatibility surface",
                                   "exact_error": audit_output}
        save(report)
        print(f"E2E Win32 compatibility gate: {audit_output}", file=sys.stderr)
        return 1
    for gate, gate_args in (("portable import mapping",
                        ["tools/generate_win32_portable_cases.py", "--check"]),
                       ("synthetic handle width",
                        ["tools/audit_win32_handle_width.py"])):
        code, gate_output = run([sys.executable, python_path(ROOT / gate_args[0]),
                                 *gate_args[1:]])
        if code:
            report["first_failure"] = {"phase": gate, "exact_error": gate_output}
            save(report)
            print(f"E2E {gate} gate: {gate_output}", file=sys.stderr)
            return 1
    if args.link_only:
        report["packaging"] = "SKIPPED (--link-only)"
        report["linked_elf"] = {"path": elf.relative_to(ROOT).as_posix(),
                                "bytes": elf.stat().st_size,
                                "sha256": hashlib.sha256(elf.read_bytes()).hexdigest().upper()}
        save(report)
        print(f"Switch ARM64 ELF link and audit PASS (NRO not packaged): {elf}")
        return 0
    tools_bin = DEVKITPRO / "tools/bin"
    suffix = ".exe" if os.name == "nt" else ""
    nacp = BUILD / f"{artifact_stem}.nacp"
    nro = BUILD / f"{artifact_stem}.nro"
    code, output = run([str(tools_bin / ("nacptool" + suffix)), "--create",
                        "Space Rangers HD: A War Apart save-test v168" if args.enable_experimental_saves
                        else "Space Rangers HD: A War Apart E2E-4 Combined" if args.experimental_e2e4_combined
                        else "Space Rangers HD: A War Apart E2E Audio ON" if args.experimental_audio_on
                        else "Space Rangers HD: A War Apart E2E", "sklart", "0.0.1", native_path(nacp)])
    if not code:
        code, output = run([str(tools_bin / ("elf2nro" + suffix)), native_path(elf),
                            native_path(nro), "--nacp=" + native_path(nacp),
                            "--icon=" + native_path(SWITCH / "assets/icon.jpg")])
    if code or not nro.is_file():
        report["first_failure"] = {"phase": "NRO packaging", "exact_error": output}
        save(report)
        return 1
    strings_tool = DEVKITA64 / "bin" / ("aarch64-none-elf-strings.exe" if os.name == "nt" else "aarch64-none-elf-strings")
    code, strings_output = run([str(strings_tool), native_path(elf)])
    if code:
        report["first_failure"] = {"phase": "symbol audit", "exact_error": strings_output}
        save(report)
        return 1
    report["windows_only_apis_encountered"] = sorted({
        line.strip().lower() for line in strings_output.splitlines()
        if re.fullmatch(r"[a-z0-9_.-]+\.dll", line.strip(), re.IGNORECASE)
    })
    nro_bytes = nro.read_bytes()
    # A dirty developer build may change source without a new Git commit.
    # Keep each distinct output immutable, while clean CI names stay tied to
    # the exact commit.
    content_suffix = "-" + hashlib.sha256(nro_bytes).hexdigest()[:12] if dirty_sources else ""
    candidate = BUILD / f"{artifact_stem}-{build_id}{content_suffix}.nro"
    if candidate.exists():
        if candidate.read_bytes() != nro_bytes:
            report["first_failure"] = {
                "phase": "immutable NRO", "exact_error": f"candidate differs: {candidate}"
            }
            save(report)
            return 1
    else:
        candidate.write_bytes(nro_bytes)
    elf_bytes = elf.read_bytes()
    matching_elf = BUILD / f"{artifact_stem}-{build_id}{content_suffix}.elf"
    if matching_elf.exists():
        if matching_elf.read_bytes() != elf_bytes:
            report["first_failure"] = {
                "phase": "immutable ELF", "exact_error": f"matching ELF differs: {matching_elf}"
            }
            save(report)
            return 1
    else:
        matching_elf.write_bytes(elf_bytes)
    report["matching_elf"] = {"path": matching_elf.relative_to(ROOT).as_posix(),
                              "bytes": len(elf_bytes),
                              "sha256": hashlib.sha256(elf_bytes).hexdigest().upper()}
    report["nro"] = {"path": candidate.relative_to(ROOT).as_posix(),
                     "working_path": nro.relative_to(ROOT).as_posix(),
                     "bytes": len(nro_bytes),
                     "sha256": hashlib.sha256(nro_bytes).hexdigest().upper(),
                     "status": "SOFTWARE AUDIT PASS; hardware not tested"}
    from ci_stage_switch_artifacts import matching_build_id
    try:
        report["build_id"] = matching_build_id(nro_bytes, elf_bytes)
    except ValueError as error:
        report["first_failure"] = {"phase": "Build ID", "exact_error": str(error)}
        save(report)
        return 1
    save(report)
    print(f"E2E ARM64 ELF: {elf}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
