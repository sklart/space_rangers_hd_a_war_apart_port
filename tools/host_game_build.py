"""Build the complete effective original game for an isolated Linux host probe.

The same disposable source generators used by the experimental Switch build
are applied here.  This is a host diagnostic executable, never a replacement
for the ARM64 build or a hardware test.
"""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

from compile_cache import compile_object, dependency_paths, object_current
from script_width_overrides import prepare_script_source_overlay
from gamesettings_cache_trace import apply as apply_cachegi_trace
from ui_pointer_width_overrides import apply as apply_ui_width_overrides
from runtime_compat_overrides import prepare_runtime_overlay
from source_compat_overrides import generated_source
from prepare_rangers_sources import PORTABLE_REPLACEMENTS, original_units, prepare_game, prepare_runtime
from source_patches import clean_revision, prepare, relative_path, write_changed


ROOT = Path(__file__).resolve().parents[1]
GAME = ROOT / "upstream/cpp"
SWITCH = ROOT / "port/switch"
BUILD = SWITCH / "build/e2e5-host-game/reproducible"
PATCH_NAMES = ("gr_main_portable.patch", "gr_main_zlib_portable.patch",
               "dat_zlib_guard.patch")
PATCHED_NAMES = ("GR_Main.cpp", "EC_BlockPar.cpp", "EC_Data.cpp")
PLATFORM_NAMES = (
    "win32_calendar.cpp", "win32_events.cpp", "win32_file_match.cpp",
    "win32_file_search.cpp", "threading.cpp", "rangers_audio_bridge.cpp",
    "vorbis_decoder.cpp", "quicksave_transaction.cpp",
    "sdl_audio_output.cpp", "ec_file_adapter.cpp", "game_path.cpp",
    "input_platform.cpp", "okgf_bridge.cpp", "package.cpp",
    "renderer_platform.cpp", "runtime_platform.cpp", "user_root.cpp",
    "win32_compat_clipboard.cpp", "win32_compat_files.cpp",
    "win32_compat_filetime.cpp", "win32_compat_gdi.cpp",
    "win32_compat_heap.cpp", "win32_compat_messages.cpp",
    "win32_compat_modules.cpp", "win32_compat_okgf.cpp",
    "win32_compat_process.cpp", "win32_compat_registry.cpp",
    "win32_compat_sync.cpp", "win32_compat_text.cpp",
    "win32_compat_window.cpp", "win32_compat_winmm.cpp",
    "win32_compat.cpp", "win32_handles.cpp", "zlib_bridge.cpp",
)


def command(args: list[str], cwd: Path = ROOT) -> str:
    result = subprocess.run(args, cwd=cwd, capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(f"command failed ({result.returncode}): {args[:3]}\n"
                           + (result.stdout + result.stderr)[-4000:])
    return result.stdout.strip()


def native_git() -> str:
    if sys.platform.startswith("linux") and Path("/mnt/c/Program Files/Git/cmd/git.exe").is_file():
        return "/mnt/c/Program Files/Git/cmd/git.exe"
    return shutil.which("git") or "git"


def patched_sources() -> dict[str, Path]:
    destination = BUILD / "patched-upstream"
    stamp = destination / "patch-inputs.json"
    inputs = [*(GAME / "src" / name for name in PATCHED_NAMES),
              *(SWITCH / "platform" / name for name in PATCH_NAMES)]
    digest = {str(path.relative_to(ROOT)): hashlib.sha256(path.read_bytes()).hexdigest()
              for path in inputs}
    expected = json.dumps(digest, sort_keys=True, indent=2) + "\n"
    if not (stamp.is_file() and stamp.read_text(encoding="utf-8") == expected and
            all((destination / "src" / name).is_file() for name in PATCHED_NAMES)):
        (destination / "src").mkdir(parents=True, exist_ok=True)
        for name in PATCHED_NAMES:
            shutil.copyfile(GAME / "src" / name, destination / "src" / name)
        for name in PATCH_NAMES:
            patch = SWITCH / "platform" / name
            if native_git().endswith("git.exe") and sys.platform.startswith("linux"):
                patch_arg = command(["wslpath", "-w", str(patch)])
            else:
                patch_arg = str(patch)
            command([native_git(), "apply",
                     "--directory=" + destination.relative_to(ROOT).as_posix(),
                     "--ignore-space-change", patch_arg])
        if "portable user root is unavailable" not in (
                destination / "src/GR_Main.cpp").read_text(encoding="utf-8"):
            raise RuntimeError("GR_Main disposable portability patch missing")
        stamp.write_text(expected, encoding="utf-8")
    return {name: destination / "src" / name for name in PATCHED_NAMES}


def build_okgf(profile: str, source: Path, cmake: str, jobs: int) -> Path:
    location = BUILD / "okgf"
    command([cmake, "-S", str(source), "-B", str(location),
             "-DOKGF_MATH_BACKEND=NATIVE",
             "-DCMAKE_BUILD_TYPE=" + ("Release" if profile == "optimized" else "Debug")])
    command([cmake, "--build", str(location), "--parallel", str(min(2, jobs))])
    library = location / "libokgf.so"
    if not library.is_file():
        raise RuntimeError("host OKGF library missing")
    return library


def source_overlay() -> Path:
    destination = BUILD / "source-overlay"
    stamp = BUILD / "source-overlay-inputs.json"
    tracked_source_changes = command(
        [native_git(), "status", "--porcelain", "--", "upstream/cpp/src"])
    scripts = (ROOT / "tools/script_width_overrides.py",
               ROOT / "tools/rangers_runtime_safety_overrides.py",
               ROOT / "tools/ui_pointer_width_overrides.py")
    fingerprint = {
        "git_head": command([native_git(), "rev-parse", "HEAD"]),
        "upstream_status": tracked_source_changes,
        "generators": {path.name: hashlib.sha256(path.read_bytes()).hexdigest()
                       for path in scripts},
    }
    rendered = json.dumps(fingerprint, sort_keys=True, indent=2) + "\n"
    required = ("types/aScript.hpp", "types/EC_Expression.hpp",
                "types/GI_MessageLoop.hpp", "aScript.cpp", "aScriptFun.cpp",
                "EC_Expression.cpp")
    if (not tracked_source_changes and stamp.is_file() and
            stamp.read_text(encoding="utf-8") == rendered and
            all((destination / name).is_file() for name in required)):
        return destination
    prepare_script_source_overlay(GAME / "src", destination)
    stamp.write_text(rendered, encoding="utf-8")
    return destination


def source_map() -> tuple[list[tuple[Path, Path]], dict[str, str]]:
    overlay = source_overlay()
    prepare_runtime_overlay(GAME / "runtime", BUILD / "runtime-overlay")
    patched = patched_sources()
    cache_path = BUILD / "effective-source-cache.json"
    generators = (ROOT / "tools/source_compat_overrides.py",
                  ROOT / "tools/generation_performance_overrides.py",
                  ROOT / "tools/switch_arcade_touch_overrides.py",
                  ROOT / "tools/package_exception_safety_overrides.py",
                  ROOT / "tools/rangers_runtime_safety_overrides.py",
                  ROOT / "tools/cache_exception_safety_overrides.py",
                  ROOT / "tools/geometry_trig_overrides.py",
                  ROOT / "tools/ui_pointer_width_overrides.py",
                  ROOT / "tools/gamesettings_cache_trace.py")
    generators += (ROOT / 'tools/collision_stop_query_overrides.py',)
    generators += tuple(ROOT / 'tools' / name for name in (
        'matrixgame_campaign_overrides.py', 'matrixgame_campaign_cleanup_overrides.py',
        'matrixgame_campaign_snapshot_overrides.py', 'matrixgame_campaign_revolution_overrides.py', 'matrixgame_campaign_exception_overrides.py', 'matrixgame_campaign_caller_overrides.py', 'matrixgame_native_ui_input_overrides.py'))
    generator_hashes = {path.name: hashlib.sha256(path.read_bytes()).hexdigest()
                        for path in generators}
    try:
        previous = json.loads(cache_path.read_text(encoding="utf-8"))
    except (FileNotFoundError, json.JSONDecodeError):
        previous = {}
    cached_entries = (previous.get("entries", {})
                      if previous.get("generator_hashes") == generator_hashes else {})
    next_entries = {}
    mapping: list[tuple[Path, Path]] = []
    manifest: dict[str, str] = {}
    originals = sorted((GAME / "src").glob("*.cpp")) + [GAME / "runtime/runtime.cpp"]
    for source in originals:
        if source.name == "program.cpp" or source.name in PORTABLE_REPLACEMENTS:
            manifest[source.relative_to(ROOT).as_posix()] = "replaced by host entrypoint / portable EC_File adapter"
            continue
        source_input = patched.get(source.name,
            overlay / source.name if source.parent == GAME / "src" else source)
        key = source.relative_to(ROOT).as_posix()
        source_stat = source_input.stat()
        fingerprint = [str(source_input.relative_to(ROOT)), source_stat.st_size,
                       source_stat.st_mtime_ns]
        prior = cached_entries.get(key, {})
        candidate = ROOT / prior.get("effective", "") if prior.get("effective") else None
        if prior.get("fingerprint") == fingerprint and candidate and candidate.is_file():
            effective = candidate
        else:
            effective = generated_source(source_input, BUILD / "generated" / source.name,
                                         audio_on=True, e2e5_profile=True,
                                         script_width=True)
            if source.parent == GAME / "src":
                current = effective.read_text(encoding="utf-8")
                rendered = apply_ui_width_overrides(source.name, current)
                if source.name == "EC_CacheGI.cpp":
                    rendered = apply_cachegi_trace(rendered)
                if rendered != current:
                    effective = BUILD / "generated-ui" / source.name
                    effective.parent.mkdir(parents=True, exist_ok=True)
                    if not effective.is_file() or effective.read_text(encoding="utf-8") != rendered:
                        effective.write_text(rendered, encoding="utf-8")
        next_entries[key] = {"fingerprint": fingerprint,
                             "effective": effective.relative_to(ROOT).as_posix()}
        mapping.append((source, effective))
        manifest[source.relative_to(ROOT).as_posix()] = effective.relative_to(ROOT).as_posix()
    for name in PLATFORM_NAMES:
        source = SWITCH / "platform" / name
        mapping.append((source, source))
        manifest[source.relative_to(ROOT).as_posix()] = source.relative_to(ROOT).as_posix()
    main = ROOT / "tools/host_game_main.cpp"
    mapping.append((main, main))
    manifest[main.relative_to(ROOT).as_posix()] = main.relative_to(ROOT).as_posix()
    cache_path.write_text(json.dumps({"generator_hashes": generator_hashes,
                                      "entries": next_entries}, sort_keys=True) + "\n",
                          encoding="utf-8")
    return mapping, manifest


def dependencies_current(obj: Path, effective: Path, flags_stamp: Path,
                         file_stamps: dict[Path, tuple[bool, int]]) -> bool:
    return object_current(obj, obj.with_suffix(".d"), [effective], flags_stamp, file_stamps)


def checked_switch_sources(metadata: Path) -> tuple[Path, dict, Path, dict]:
    metadata = metadata.resolve()
    if not metadata.is_relative_to(ROOT / "build"):
        raise RuntimeError("--source-build must be under repository build")
    source_report = json.loads(metadata.read_text(encoding="utf-8"))
    arm = metadata.parent / "rangers"
    report_bytes = (arm / "build-report.json").read_bytes()
    if hashlib.sha256(report_bytes).hexdigest() != source_report["rangers_report_sha256"]:
        raise RuntimeError("Rangers source report differs from the verified Switch build")
    report = json.loads(report_bytes)
    map_bytes = (arm / "effective-source-map.json").read_bytes()
    map_hash = report.get("effective_source_map_sha256")
    if map_hash is not None and hashlib.sha256(map_bytes).hexdigest() != map_hash:
        raise RuntimeError("Switch source map differs from the verified Switch build")
    arm_map = json.loads(map_bytes)
    expected = report["effective_sources_sha256"]
    if set(expected) != arm_map.keys():
        raise RuntimeError("Switch source map membership changed")
    for original, effective in arm_map.items():
        path = (ROOT / effective).resolve()
        if not path.is_relative_to(ROOT) or hashlib.sha256(path.read_bytes()).hexdigest() != expected[original]:
            raise RuntimeError(f"Switch translation unit changed: {original}")
    for relative, expected_hash in report.get("effective_overlay_headers_sha256", {}).items():
        path = (arm / relative).resolve()
        if not path.is_relative_to(arm) or hashlib.sha256(path.read_bytes()).hexdigest() != expected_hash:
            raise RuntimeError(f"Switch overlay header changed: {relative}")
    for relative, expected_hash in report.get("runtime_platform_headers_sha256", {}).items():
        path = (ROOT / relative).resolve()
        if not path.is_relative_to(SWITCH / "platform") or hashlib.sha256(path.read_bytes()).hexdigest() != expected_hash:
            raise RuntimeError(f"Switch runtime platform header changed: {relative}")
    runtime = (arm / report.get("runtime_headers", "runtime-overlay")).resolve()
    if not runtime.is_relative_to(arm) or not (runtime / "windows.hpp").is_file():
        raise RuntimeError("Switch runtime header overlay is missing")
    return arm, arm_map, runtime, report


def historical_patch_manifest(git: str, commit: str, name: str, output: Path) -> Path:
    directory = Path("patches") / name

    def read_at(path: Path) -> bytes:
        return subprocess.check_output([git, "show", f"{commit}:{path.as_posix()}"], cwd=ROOT)

    raw_manifest = read_at(directory / "manifest.json")
    for group in json.loads(raw_manifest)["groups"]:
        patch = relative_path(group["patch"])
        write_changed(output / patch, read_at(directory / patch))
    result = output / "manifest.json"
    write_changed(result, raw_manifest)
    return result


def main() -> int:
    global BUILD
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--build-dir", type=Path, help="use a dedicated repository build subdirectory")
    source_selection = parser.add_mutually_exclusive_group()
    source_selection.add_argument("--switch-effective", action="store_true",
                                  help="replay the archived ARM64 source preparation")
    source_selection.add_argument("--source-build", type=Path,
                                  help="compile effective sources from a current Switch source-build.json")
    source_selection.add_argument("--product", action="store_true",
                                  help="prepare the checked product sources locally")
    parser.add_argument("--rangers-patches-at", help="use committed Rangers and runtime patches")
    parser.add_argument("--prepare-only", action="store_true",
                        help="write the checked product source plan without compiling or linking")
    parser.add_argument("--cmake", default="cmake")
    parser.add_argument("--profile", choices=("functional", "debug", "optimized"),
                        default="functional")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    if args.rangers_patches_at and not args.product:
        parser.error("--rangers-patches-at requires --product")
    if args.prepare_only and (not args.product or not args.build_dir):
        parser.error("--prepare-only requires --product and --build-dir")
    if args.profile != "functional":
        BUILD = SWITCH / "build/e2e5-host-game" / args.profile
    if args.product:
        BUILD = ROOT / "build/host" / ("release" if args.profile == "optimized" else args.profile)
    elif args.source_build:
        BUILD = ROOT / "build/switch/host-check" / args.profile
    elif args.switch_effective:
        BUILD = SWITCH / "build/e2e5-host-game/switch-effective"
    if args.build_dir:
        BUILD = args.build_dir.resolve()
        if (ROOT / "build").resolve() not in BUILD.parents:
            parser.error("--build-dir must be a dedicated directory under repository build")
    BUILD.mkdir(parents=True, exist_ok=True)
    git = native_git()
    build_git = command([git, "rev-parse", "HEAD"])
    status_command = [git, "status", "--porcelain", "--untracked-files=all"]
    if args.prepare_only:
        # The Windows build validates each pinned submodule separately.
        status_command.append("--ignore-submodules=all")
    dirty = bool(command(status_command))
    use_switch_sources = args.switch_effective or args.source_build is not None
    checked_product = args.product or args.source_build is not None
    product_inputs = {}
    patch_commit = None
    okgf_source = ROOT / "upstream/okgf"
    if args.product:
        overlay_headers = BUILD / "rangers/source-overlay"
        runtime_headers = BUILD / "rangers/runtime-preparation/source"
        revision = clean_revision(GAME, "git")
        if args.rangers_patches_at:
            patch_commit = command([git, "rev-parse", "--verify", "--end-of-options",
                                    f"{args.rangers_patches_at}^{{commit}}"]).strip()
            reference = BUILD / "reference-patches" / patch_commit
            manifest = historical_patch_manifest(git, patch_commit, "rangers", reference / "rangers")
            runtime_manifest = historical_patch_manifest(git, patch_commit, "rangers-runtime", reference / "runtime")
            product_inputs["rangers"] = prepare(GAME / "src", overlay_headers, manifest, revision, "git")
            product_inputs["runtime"] = prepare(ROOT, runtime_headers, runtime_manifest, revision, "git",
                                                normalize_mirror=True)
        else:
            product_inputs["rangers"] = prepare_game(ROOT, overlay_headers, revision, "git")
            product_inputs["runtime"] = prepare_runtime(ROOT, runtime_headers, revision, "git")
        mapping = [(source, overlay_headers / source.name if source.parent == GAME / "src" else source)
                   for source in original_units(GAME) if source.name not in PORTABLE_REPLACEMENTS]
    elif use_switch_sources:
        if args.source_build:
            arm, arm_map, runtime_headers, switch_inputs = checked_switch_sources(args.source_build)
            product_inputs["rangers"] = switch_inputs["source_preparation"]
            product_inputs["runtime"] = switch_inputs["runtime_source_preparation"]
        else:
            arm = SWITCH / "build/e2e-game-perf515"
            arm_map = json.loads((arm / "effective-source-map.json").read_text(encoding="utf-8"))
            runtime_headers = arm / "runtime-overlay"
        arm_links = [(line.strip().strip('"').replace('\\', '/'))
                     for line in (arm / 'link-objects.rsp').read_text().splitlines()]
        linked_game = {Path(line).stem for line in arm_links if '/upstream/' in line}
        mapping = [(ROOT / original, ROOT / effective) for original, effective in arm_map.items()
                   if Path(original).stem in linked_game and Path(original).stem != 'program']
        # Replay must also use the headers from the selected ARM64 graph.
        overlay_headers = arm / "source-overlay"
    else:
        mapping, manifest = source_map()
        overlay_headers = BUILD / "source-overlay"
        runtime_headers = BUILD / "runtime-overlay"
    if checked_product:
        prepared_okgf = BUILD / "okgf-preparation/source"
        okgf_revision = clean_revision(okgf_source, "git")
        product_inputs["okgf"] = prepare(okgf_source, prepared_okgf, ROOT / "patches/okgf/manifest.json",
                                         okgf_revision, "git", normalize_mirror=True)
        if args.source_build and product_inputs["okgf"] != switch_inputs["okgf_source_preparation"]:
            raise RuntimeError("Host OKGF source preparation differs from the verified Switch build")
        okgf_source = prepared_okgf
    instrumented_sources = args.product or use_switch_sources
    if instrumented_sources:
        # The host links its own entrypoint and portable adapters.
        mapping += [(SWITCH / "platform" / name, SWITCH / "platform" / name)
                    for name in (*PLATFORM_NAMES, "e2e515_perf.cpp")]
        main_source = ROOT / "tools/host_game_main.cpp"
        mapping.append((main_source, main_source))
        manifest = {a.relative_to(ROOT).as_posix(): b.relative_to(ROOT).as_posix()
                    for a, b in mapping}
    profile_flags = {"functional": ("-O0", "-g0"),
                     "debug": ("-O0", "-g1"),
                     "optimized": ("-O2", "-g1", "-fno-strict-aliasing")}
    flags = ["-std=gnu++20", *profile_flags[args.profile], "-DE2E_HOST_RESOLVER_TEST",
             "-DSRHD_STAGE_TRACE=1",
             "-DE2E5_HOST_SDL_WINDOW", "-DSRHD_PORTABLE_RENDERER",
             "-DSRHD_GAME_AUDIO=1", "-DSRHD_QUICKSAVE=1",
             "-ffunction-sections", "-fdata-sections", "-Wno-invalid-offsetof",
             *["-I" + str(path) for path in
               (SWITCH / "platform", overlay_headers, GAME / "src",
                runtime_headers, GAME / "runtime",
                okgf_source / "include")]]
    if instrumented_sources:
        flags += ["-DSRHD_PERFORMANCE_DIAGNOSTICS=1"]
    if args.prepare_only:
        source_plan = {
            "schema": 1,
            "target": "host",
            "hostview_protocol": 3,
            "git_head": build_git,
            "git_dirty": dirty,
            "source_preparation": product_inputs,
            "source_directories": {
                "rangers": overlay_headers.relative_to(ROOT).as_posix(),
                "runtime": runtime_headers.relative_to(ROOT).as_posix(),
            },
            "defines": [flag[2:] for flag in flags if flag.startswith("-D")],
            "units": [{"original": original.relative_to(ROOT).as_posix(),
                       "effective": effective.relative_to(ROOT).as_posix(),
                       "sha256": hashlib.sha256(effective.read_bytes()).hexdigest()}
                      for original, effective in mapping],
        }
        write_changed(BUILD / "source-plan.json",
                      (json.dumps(source_plan, indent=2) + "\n").encode())
        print(BUILD / "source-plan.json")
        return 0
    library = build_okgf(args.profile, okgf_source, args.cmake, args.jobs)
    flags_stamp = BUILD / "compile-flags.json"
    compiler = command(["g++", "--version"]).splitlines()[0]
    rendered_flags = json.dumps({"compiler": compiler,
                                 "flags": flags}, sort_keys=True) + "\n"
    if not flags_stamp.is_file() or flags_stamp.read_text(encoding="utf-8") != rendered_flags:
        flags_stamp.write_text(rendered_flags, encoding="utf-8")
    objects: list[Path] = []
    work: list[tuple[Path, Path]] = []
    file_stamps: dict[Path, tuple[bool, int]] = {}
    for original, effective in mapping:
        category = "platform" if original.parent == SWITCH / "platform" else (
            "host" if original.parent == ROOT / "tools" else "upstream")
        obj = BUILD / "objects" / category / (original.stem + ".o")
        obj.parent.mkdir(parents=True, exist_ok=True)
        objects.append(obj)
        if not dependencies_current(obj, effective, flags_stamp, file_stamps):
            work.append((effective, obj))
    if checked_product:
        print(f"Host objects: compiling {len(work)}, reusing {len(objects) - len(work)}",
              file=sys.stderr, flush=True)

    def compile_one(entry: tuple[Path, Path]) -> None:
        source, obj = entry
        compile_object("g++", flags, source, obj, command)

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        futures = {pool.submit(compile_one, entry): entry for entry in work}
        for future in as_completed(futures):
            try:
                future.result()
            except (OSError, RuntimeError) as error:
                raise RuntimeError(f"compile {futures[future][0]}: {error}") from error
    binary = BUILD / "original-game-host"
    response = BUILD / "link-objects.rsp"
    rendered_response = "\n".join(str(obj) for obj in objects) + "\n"
    if not response.is_file() or response.read_text(encoding="utf-8") != rendered_response:
        response.write_text(rendered_response, encoding="utf-8")
    need_link = (not binary.is_file() or any(
        path.stat().st_mtime_ns > binary.stat().st_mtime_ns
        for path in (*objects, library, response)))
    if need_link:
        # GNU ld repeatedly seeks through C++ objects.  Link from the Linux
        # temp filesystem so WSL does not issue thousands of random NTFS reads.
        with tempfile.TemporaryDirectory(prefix="e2e5-host-link-") as temporary:
            staging = Path(temporary)
            staged = []
            for index, obj in enumerate(objects):
                target = staging / f"{index:03d}.o"
                shutil.copyfile(obj, target)
                staged.append(target)
            staged_response = staging / "objects.rsp"
            staged_response.write_text("\n".join(str(obj) for obj in staged) + "\n",
                                       encoding="utf-8")
            staged_binary = staging / "original-game-host"
            command(["g++", "@" + str(staged_response), "-Wl,--gc-sections",
                     str(library), "-Wl,-rpath," + str(library.parent),
                     "-lz", "-lpng", "-ljpeg", "-lvorbisfile", "-lvorbis",
                     "-logg", "-lSDL2", "-lm", "-pthread", "-o",
                     str(staged_binary)])
            shutil.copyfile(staged_binary, binary)
            binary.chmod(0o755)
    report = {
        "schema": 1, "level": "COMPLETE EFFECTIVE ORIGINAL-GAME HOST LINK",
        "profile": args.profile, "compile_flags": flags,
        "save_mode": "experimental", "save_format": "RSG64/v168",
        "okgf_build_type": "Release" if args.profile == "optimized" else "Debug",
        "okgf_library_sha256": hashlib.sha256(library.read_bytes()).hexdigest(),
        "git_head": build_git, "git_dirty": dirty,
        "rangers_patch_commit": patch_commit,
        "original_translation_units": len(list((GAME / "src").glob("*.cpp"))) + 1,
        "original_units_replaced": ["program.cpp", *PORTABLE_REPLACEMENTS],
        "compiled_effective_original_units": sum(1 for source, _ in mapping
                                                  if source.parent in (GAME / "src", GAME / "runtime")),
        "platform_units": len(PLATFORM_NAMES) + int(instrumented_sources),
        "compiled_this_run": len(work), "linked_this_run": need_link,
        "link_objects": len(objects),
        "binary": str(binary), "binary_sha256": hashlib.sha256(binary.read_bytes()).hexdigest(),
        "source_map": manifest,
        "switch_effective": use_switch_sources,
        "switch_source_build": str(args.source_build.resolve()) if args.source_build else None,
        "compiled_sources_sha256": {str(effective.relative_to(ROOT)): hashlib.sha256(effective.read_bytes()).hexdigest()
                                    for _, effective in mapping},
    }
    if checked_product:
        notes = command(["env", "LC_ALL=C", "readelf", "-n", str(binary)])
        build_id = re.search(r"Build ID: ([0-9a-f]+)", notes)
        if not build_id:
            raise RuntimeError("Host ELF is missing a GNU Build ID")
        report.update(target="host", profile="release" if args.profile == "optimized" else args.profile,
                      compiler=compiler, build_id=build_id.group(1),
                      hostview_protocol=3,
                      hostview_header_sha256={
                          name: hashlib.sha256((SWITCH / "platform" / name).read_bytes()).hexdigest()
                          for name in ("hostview_sdl.hpp", "host_frame_capture.hpp")
                      },
                      source_preparation=product_inputs,
                      source_directories={"rangers": overlay_headers.relative_to(ROOT).as_posix(),
                                          "runtime": runtime_headers.relative_to(ROOT).as_posix()})
    compiled_units = []
    compiled_dependencies = set()
    for (original, effective), obj in zip(mapping, objects, strict=True):
        dependencies = dependency_paths(obj.with_suffix(".d"))
        if not dependencies or effective not in dependencies:
            raise RuntimeError('Compiler dependency does not name effective source: ' + str(obj))
        compiled_dependencies.update(path for path in dependencies if path.is_relative_to(ROOT))
        compiled_units.append({'original': original.relative_to(ROOT).as_posix(),
                               'effective': effective.relative_to(ROOT).as_posix(),
                               'object': obj.relative_to(ROOT).as_posix(),
                               'object_sha256': hashlib.sha256(obj.read_bytes()).hexdigest()})
    report['compiled_units'] = compiled_units
    report["compiled_dependencies_sha256"] = {
        path.relative_to(ROOT).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
        for path in sorted(compiled_dependencies)
    }
    (BUILD / "report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({key: value for key, value in report.items()
                     if key not in ("source_map", "compiled_units", "compiled_sources_sha256",
                                    "compiled_dependencies_sha256")}, indent=2))
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except RuntimeError as error:
        print(error, file=sys.stderr)
        raise SystemExit(1)
