"""Build the pinned Rangers objects consumed by the Switch application."""

from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

from compile_cache import compile_object, object_current
from prepare_rangers_sources import PORTABLE_REPLACEMENTS, original_units, prepare_game, prepare_runtime
from source_patches import clean_revision, prepare
from switch_okgf_build import build_okgf_archives


ROOT = Path(__file__).resolve().parents[1]
UPSTREAM = ROOT / "upstream"
GAME = UPSTREAM / "cpp"
PLATFORM = ROOT / "port/switch/platform"
PLATFORM_UNITS = """
aft_font alpha_bitmap_cpu rangers_audio_bridge
vorbis_decoder sdl_audio_output win32_calendar win32_events win32_file_match
win32_file_search threading ec_file_adapter filesystem font_cache_resolver
font_renderer font_repository gai_cpu gai_frame_sequence_cpu gai_playback_cpu
game_path gi_format0_cpu gi_format0_okgf_bridge gi_format2_cpu gi_image_cpu gi_object
graph_buffer_cpu image_cpu image_layout image_object image_okgf_bridge input_platform
okgf_bridge okgf_rle_bridge package presentation_scene quicksave_transaction
renderer_platform runtime_platform
scene_compositor simple_bitmap_cpu software_compositor tagged_text
trans_bitmap_cpu ui_cache_resolver ui_config
ui_edit ui_gai ui_graph_buffer ui_graph_button ui_input
ui_label ui_object ui_panel_scroll_bar ui_scroll_bar
ui_tree_renderer ui_window ui_zone user_root win32_compat
win32_compat_clipboard win32_compat_files win32_compat_filetime win32_compat_gdi
win32_compat_heap win32_compat_messages win32_compat_modules win32_compat_okgf
win32_compat_process win32_compat_registry win32_compat_sync win32_compat_text
win32_compat_window win32_compat_winmm win32_handles zlib_bridge
""".split()


def build_rangers(output: Path, profile: str, jobs: int, sdk: Path, cmake: str,
                  ninja: str | None, *, preflight_only: bool = False) -> dict:
    output = output.resolve()
    if not output.is_relative_to(ROOT / "build") or output == ROOT / "build":
        raise ValueError("use a dedicated repository build subdirectory")
    if profile not in ("release", "benchmark", "debug") or jobs < 1:
        raise ValueError("select a Switch profile and at least one compiler job")
    output.mkdir(parents=True, exist_ok=True)
    sdk = sdk.resolve()
    devkita64 = sdk / "devkitA64"
    portlibs = sdk / "portlibs/switch"
    suffix = ".exe" if os.name == "nt" else ""
    compiler = devkita64 / "bin" / f"aarch64-none-elf-g++{suffix}"
    git_path = Path("C:/Program Files/Git/cmd/git.exe")
    git = str(git_path) if git_path.is_file() else "git"
    env = dict(os.environ, DEVKITPRO=sdk.as_posix(), DEVKITA64=devkita64.as_posix())
    report = {"target": "switch-rangers", "build_profile": profile, "save_format": "RSG64/v168",
              "hardware_save_writes": True, "first_failure": None}
    report_path = output / ("preflight-report.json" if preflight_only else "build-report.json")
    phase = "toolchain"

    def run(command: list[str]) -> tuple[int, str]:
        result = subprocess.run(command, cwd=ROOT, env=env, capture_output=True, text=True)
        return result.returncode, (result.stdout + result.stderr).strip()

    def checked(command: list[str]) -> str:
        code, message = run(command)
        if code:
            raise RuntimeError(message or f"{command[0]} exited with code {code}")
        return message

    try:
        for path in (compiler, sdk / "libnx/include/switch.h", portlibs / "include/SDL2/SDL.h",
                     portlibs / "lib/libSDL2.a"):
            if not path.is_file():
                raise FileNotFoundError(path)

        phase = "source provenance"
        report["build_git"] = checked([git, "rev-parse", "HEAD"])
        status = checked([git, "status", "--porcelain", "--untracked-files=all", "--", ".", ":(exclude)saves/"])
        report["build_dirty"] = any(not line.endswith(" e2e-build-report.json") for line in status.splitlines())
        pins = {}
        for name in ("cpp", "okgf", "matrixgame"):
            revision = clean_revision(UPSTREAM / name, git)
            if revision != checked([git, "rev-parse", f"HEAD:upstream/{name}"]):
                raise ValueError(f"{name} submodule does not match the recorded revision")
            pins[name] = revision
        report["pinned_submodules"] = pins

        phase = "source preparation"
        overlay = output / "source-overlay"
        runtime = output / "runtime-preparation/source"
        report["source_preparation"] = prepare_game(ROOT, overlay, pins["cpp"], git)
        report["runtime_source_preparation"] = prepare_runtime(ROOT, runtime, pins["cpp"], git)
        report["runtime_headers"] = runtime.relative_to(output).as_posix()
        heap_header = PLATFORM / "heap_reserve.hpp"
        report["runtime_platform_headers_sha256"] = {
            heap_header.relative_to(ROOT).as_posix(): hashlib.sha256(heap_header.read_bytes()).hexdigest(),
        }
        sources = original_units(GAME)
        effective = {source: overlay / source.name if source.parent == GAME / "src" else source
                     for source in sources}
        source_map = {source.relative_to(ROOT).as_posix(): chosen.relative_to(ROOT).as_posix()
                      for source, chosen in effective.items()}
        if len(set(source_map.values())) != len(sources) or len(sources) != 297:
            raise ValueError("Rangers source graph is incomplete or ambiguous")
        map_path = output / "effective-source-map.json"
        map_path.write_text(json.dumps(source_map, sort_keys=True, indent=2) + "\n", encoding="utf-8")

        phase = "source import audits"
        audit = [sys.executable, str(ROOT / "tools/audit_win32_surface.py")]
        checked([*audit, "--check"])
        checked([sys.executable, str(ROOT / "tools/generate_okgf_compat_exports.py")])
        effective_audit = [*audit, "--effective", "--build-root", str(output),
                           "--manifest", str(output / "effective-import-manifest.json"), "--product"]
        checked(effective_audit)
        checked([*effective_audit, "--check"])

        phase = "OKGF source preparation"
        okgf = output / "okgf-preparation/source"
        report["okgf_source_preparation"] = prepare(UPSTREAM / "okgf", okgf,
            ROOT / "patches/okgf/manifest.json", pins["okgf"], git)
        report["preflight"] = "PASS"
        if preflight_only:
            return report

        phase = "compiler configuration"
        flags = ["-std=gnu++20", "-D__SWITCH__", "-march=armv8-a+crc+crypto", "-mtune=cortex-a57",
                 "-mtp=soft", "-fPIE", "-ffunction-sections", "-fdata-sections", "-g1"]
        flags += ["-O0", "-DE2E_DIAGNOSTICS=1"] if profile == "debug" else [
            "-O2", "-fno-strict-aliasing", "-DE2E_DIAGNOSTICS=0"]
        flags += ["-DSRHD_STAGE_TRACE=0", "-DSRHD_RANGERS_DISABLE_LEGACY_PROFILING=1",
                  "-DSRHD_QUICKSAVE=1", "-DSRHD_GAME_AUDIO=1",
                  f"-DSRHD_SAVE_REFERENCE_DETAILS={int(profile == 'debug')}",
                  f"-DSRHD_CAMPAIGN_PROFILING={int(profile != 'release')}",
                  f"-DSRHD_RESOURCE_PROFILING={int(profile == 'debug')}"]
        roots = [sdk / "libnx/include", portlibs / "include", runtime, PLATFORM, overlay,
                 GAME / "src", GAME / "runtime", UPSTREAM / "okgf/include"]
        flags += ["-I" + str(path) for path in roots]
        flags += ["-ffile-prefix-map=" + path + "=generated/rangers"
                  for path in dict.fromkeys((str(output), output.as_posix()))]
        version = checked([str(compiler), "--version"]).splitlines()[0]
        stamp = output / "compile-flags.txt"
        fingerprint = json.dumps({"compiler": str(compiler.resolve()), "compiler_version": version,
                                  "flags": flags}, sort_keys=True, indent=2) + "\n"
        if not stamp.is_file() or stamp.read_text(encoding="utf-8") != fingerprint:
            stamp.write_text(fingerprint, encoding="utf-8")
        report["compile_fingerprint_sha256"] = hashlib.sha256(fingerprint.encode()).hexdigest().upper()
        pacman = shutil.which("dkp-pacman") or shutil.which("pacman")
        if not pacman and (candidate := sdk / "msys2/usr/bin/pacman.exe").is_file():
            pacman = str(candidate)
        toolchain = {"compiler": version, "flags": [flag for flag in flags if not flag.startswith("-I")]}
        for package in ("devkitA64", "libnx"):
            code, installed = run([pacman, "-Q", package]) if pacman else (1, "")
            toolchain[package] = "UNKNOWN" if code else installed
        report["toolchain"] = toolchain

        phase = "Rangers object compilation"
        units = [(chosen, output / "upstream" / f"{source.stem}.o") for source, chosen in effective.items()]
        units += [(PLATFORM / f"{stem}.cpp", output / "platform" / f"{stem}.o") for stem in PLATFORM_UNITS]
        if len({obj for _, obj in units}) != len(units):
            raise ValueError("Rangers object output paths overlap")
        for directory in ("upstream", "platform"):
            (output / directory).mkdir(exist_ok=True)

        def compile_unit(unit: tuple[Path, Path]) -> bool:
            source, obj = unit
            if object_current(obj, obj.with_suffix(".d"), [source], stamp):
                return False
            try:
                compile_object(str(compiler), flags, source, obj, checked)
            except (OSError, RuntimeError) as error:
                raise RuntimeError(f"{source.relative_to(ROOT)}: {error}") from error
            return True

        with ThreadPoolExecutor(max_workers=jobs) as pool:
            compiled = sum(pool.map(compile_unit, units))
        replacements = {Path(name).stem for name in PORTABLE_REPLACEMENTS}
        objects = [obj for _, obj in units if obj.parent.name != "upstream" or obj.stem not in replacements]
        report.update(compiled_objects_this_run=compiled, reused_objects_this_run=len(units) - compiled,
                      link_objects=len(objects))

        phase = "OKGF library build"
        okgf_library, softfloat = build_okgf_archives(okgf, output / "okgf",
            "debug" if profile == "debug" else "release",
            repository=ROOT, generated_root=output, devkita64=devkita64, portlibs=portlibs,
            cmake=cmake, ninja=ninja, native_ninja=True, normalize_make_paths=False,
            render_path=str, native_tool_path=str, run=run, stamp_name="configuration.json")
        response = output / "link-objects.rsp"
        response.write_text("\n".join(f'"{obj.as_posix()}"' for obj in objects) + "\n", encoding="utf-8")
        report["object_inputs"] = {name: path.relative_to(ROOT).as_posix() for name, path in {
            "response_file": response, "effective_source_map": map_path,
            "okgf_archive": okgf_library, "softfloat_archive": softfloat,
        }.items()}
        report["effective_sources_sha256"] = {
            name: hashlib.sha256((ROOT / path).read_bytes()).hexdigest() for name, path in source_map.items()
        }
        report["effective_source_map_sha256"] = hashlib.sha256(map_path.read_bytes()).hexdigest()
        report["effective_overlay_headers_sha256"] = {
            path.relative_to(output).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
            for tree in (overlay, runtime) for path in sorted(tree.rglob("*"))
            if path.is_file() and path.suffix in {".h", ".hpp"}
        }
        print(f"Compiled {compiled} objects, reused {len(units) - compiled}; integrated link inputs ready")
        return report
    except (OSError, ValueError, RuntimeError, subprocess.CalledProcessError) as error:
        report["first_failure"] = {"phase": phase, "exact_error": str(error)}
        raise
    finally:
        report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
