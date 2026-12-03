"""Run the host and integration suites for the Switch port."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]


def digest(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def run_checked(output: Path, label: str, *args, report: Path | None = None) -> None:
    print(f"Running {label}", flush=True)
    log = output / f"{label}.log"
    with log.open("wb") as stream:
        if report is None:
            result = subprocess.run(args, cwd=ROOT, stdout=stream, stderr=subprocess.STDOUT)
        else:
            with report.open("wb") as stdout:
                result = subprocess.run(args, cwd=ROOT, stdout=stdout, stderr=stream)
    if result.returncode:
        raise RuntimeError(f"{label} exited with code {result.returncode}. See {log}")


def host_suite(output: Path, preset: str, jobs: int) -> None:
    run_checked(output, f"{preset}-configure", "cmake", "--preset", preset)
    run_checked(output, f"{preset}-build", "cmake", "--build", "--preset", preset, "--parallel", str(jobs))
    run_checked(output, preset, "ctest", "--preset", preset, "--no-tests=error")


def matrixgame_suite(output: Path, build: Path, jobs: int, sdk: Path) -> None:
    engine = ROOT / "port/matrixgame/native-engine"
    sanitizers = ("env", "ASAN_OPTIONS=detect_leaks=1:halt_on_error=1", "UBSAN_OPTIONS=halt_on_error=1")
    sdk_include = sdk.resolve() / "libnx/include"
    if (sdk_include / "deko3d.hpp").is_file():
        deko = ROOT / "port/matrixgame/deko"
        fixture = output / "canvas-upload-check"
        run_checked(output, "canvas-upload-build", "c++", "-std=c++20", "-O1", "-g", "-UNDEBUG",
                    "-fno-pie", "-no-pie", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                    "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                    "-I", sdk_include, "-I", deko, "-I", engine, "-I", ROOT / "port/matrixgame/native-core",
                    ROOT / "tests/test_matrixgame_canvas_upload.cpp", deko / "texture_store.cpp",
                    engine / "native_texture.cpp", "-o", fixture)
        run_checked(output, "canvas-upload-sanitizers", *sanitizers, fixture)
    run_checked(output, "matrixgame-configure", "cmake", "-S", engine,
                "-B", build, "-DCMAKE_BUILD_TYPE=RelWithDebInfo", "-DSRHD_SWITCH_PRODUCT=ON",
                "-DCORE_SANITIZERS=ON", "-DBUILD_TESTING=ON")
    targets = ("cursor-input", "applet-lifecycle", "frame-profiler", "navigation-test", "state-contract",
               "lifecycle-test", "big-buffer-test", "buffer-fault-test")
    run_checked(output, "matrixgame-build", "cmake", "--build", build, "--parallel", str(jobs),
                "--target", "matrixgame-rangers-canvas-pixels", "matrixgame-texture-residency-contract",
                *(f"matrixgame-native-{target}" for target in targets))
    cases = ("cursor-input|applet-lifecycle|frame-profiler|navigation-contract|lifecycle-contract|"
             "big-buffer-contract|buffer-allocation-fault|state-contract")
    run_checked(output, "matrixgame-sanitizers", *sanitizers, "ctest", "--test-dir", build,
                "--output-on-failure", "--no-tests=error", "-R",
                f"^matrixgame-(native-({cases})|rangers-canvas-pixels|texture-residency-contract)$")


def stage_battle_fixture(output: Path, game_root: Path) -> Path:
    fixture = output / "native-input"
    configs = ROOT / "upstream/matrixgame/MatrixGame"
    inputs = {}
    for relative, root in (("CFG/robots/data.txt", configs), ("CFG/robots/iface.txt", configs),
                           ("DATA/robots.pkg", game_root)):
        source = root / relative
        copied = fixture / relative
        copied.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, copied)
        inputs[str(source)] = digest(source)
        if digest(copied) != inputs[str(source)]:
            raise RuntimeError(f"Battle fixture copy differs: {source}")
    (output / "battle-fixture-sources.json").write_text(json.dumps(inputs, indent=2) + "\n", encoding="utf-8")
    return fixture


def windows_battle_suite(output: Path, args) -> None:
    fixture = args.battle_fixture or stage_battle_fixture(output, args.game_root)
    engine, rangers, okgf, link = (output / name for name in ("engine", "rangers", "okgf", "link"))
    tools = ROOT / "tools"
    run_checked(output, "matrixgame-build", sys.executable, tools / "matrixgame_reference_native_run_build.py",
                "--product", "--output", engine, "--jobs", str(args.jobs))
    run_checked(output, "rangers-build", sys.executable, tools / "matrixgame_reference_rangers_objects.py",
                "--host-report", args.host_report, "--matrixlib-source", engine / "core/prepared-source",
                "--output", rangers, "--jobs", str(args.jobs))
    run_checked(output, "okgf-build", sys.executable, tools / "matrixgame_reference_okgf_build.py",
                "--product", "--output", okgf, "--jobs", str(args.jobs))
    host_report = json.loads(args.host_report.read_bytes())
    windows_okgf = json.loads((okgf / "result.json").read_bytes())["source_preparation"]
    if windows_okgf != host_report["source_preparation"]["okgf"]:
        raise ValueError("Windows battle OKGF source preparation differs from the checked host build")
    run_checked(output, "battle-link", sys.executable, tools / "matrixgame_reference_frun_link.py",
                "--engine", engine, "--rangers", rangers, "--okgf", okgf / "okgf.lib", "--output", link)
    run_checked(output, "battle-runtime", sys.executable, tools / "matrixgame_reference_two_battles_runtime.py",
                "--binary", link / "gov-frun.exe", "--output", output / "runtime",
                "--fixture", fixture, "--game-root", args.game_root,
                "--require-pad-checks", "--require-resource-checks")
    if args.battle_fixture is None:
        inputs = json.loads((output / "battle-fixture-sources.json").read_bytes())
        for path, expected in inputs.items():
            if digest(Path(path)) != expected:
                raise RuntimeError(f"Original battle input changed: {path}")


def windows_references(output: Path, args) -> None:
    evidence = args.windows_reference
    if args.windows_python:
        reference_dir = output / "windows-reference"
        script, target = (
            subprocess.check_output(["wslpath", "-w", path], text=True).strip()
            for path in (ROOT / "tools/matrixgame_stencil_checks.py", reference_dir)
        )
        run_checked(output, "windows-reference", args.windows_python, script, "windows", "--output", target)
        evidence = reference_dir / "result.json"
    report = json.loads(evidence.read_bytes())
    inputs = report["source_sha256"]
    required = {
        "tests/matrixgame_stencil_windows.cpp",
        "tests/matrixgame_material_gl_reference.hpp",
        "port/matrixgame/deko/fixed_vertex.cpp",
        "port/matrixgame/deko/material.frag.glsl",
        "port/matrixgame/deko/material_combiner.cpp",
        "tools/matrixgame_stencil_checks.py",
    }
    if (report.get("status") != "PASS" or not required <= inputs.keys()
            or {step["label"] for step in report["commands"] if step["exit"] == 0} != {"build", "runtime"}):
        raise ValueError(f"Windows rendering reference did not pass: {evidence}")
    for relative, expected in inputs.items():
        path = (ROOT / relative).resolve()
        if not path.is_relative_to(ROOT) or digest(path) != expected:
            raise ValueError(f"Windows rendering reference has different source: {relative}")
    for name, key in (("stencil.golden", "golden_sha256"), ("shadow-scenes.bin", "shadow_scene_sha256")):
        if digest(evidence.parent / name) != report[key]:
            raise ValueError(f"Windows rendering reference differs: {name}")
    (output / "windows-reference-source.txt").write_text(f"{evidence}\n{digest(evidence)}\n", encoding="utf-8")


def campaign(output: Path, args) -> None:
    campaign_dir = output / "campaign-build"
    run_checked(output, "campaign-build", sys.executable, ROOT / "tools/build.py",
                "--target", "host", "--source-build", args.source_build, "--profile", "release",
                "--build-dir", campaign_dir, "--jobs", str(args.jobs))
    probe = (
        sys.executable, ROOT / "tools/e2e5_host_game_probe.py",
        "--binary", campaign_dir / "original-game-host", "--library-dir", campaign_dir / "okgf",
        "--game-root", args.game_root, "--timeout", str(args.campaign_timeout),
    )
    results = {}
    steps = (
        ("takeoff", ("--auto-takeoff",), ("takeoff_loading_dispatched", "post_takeoff_screen_60_frames")),
        ("save", ("--auto-start-game", "--auto-select-dialog", "--auto-advance-dialog", "--auto-quicksave"), ()),
    )
    for label, flags, markers in steps:
        report = output / f"campaign-{label}.json"
        run_checked(output, f"campaign-{label}", *probe, *flags, report=report)
        results[label] = campaign_result(report, markers)
    save = results["save"].get("quicksave")
    if not save or results["save"].get("save_format") != "RSG64/v168":
        raise RuntimeError("Campaign quicksave did not publish an RSG64/v168 slot")
    path = Path(save["path"])
    if path.stat().st_size != save["size"] or digest(path) != save["sha256"]:
        raise RuntimeError("Campaign quicksave differs from the slot reported by the probe")
    run_checked(output, "campaign-save-format", sys.executable, ROOT / "tools/e2e512_save_preview_probe.py",
                path, report=output / "campaign-save-format.json")

    reload = output / "campaign-reload.json"
    run_checked(output, "campaign-reload", *probe, "--load-save", path, "--load-end-turns", "1", report=reload)
    loaded = campaign_result(reload, (
        "load_file_unchanged", "load_screen_dispatched", "loaded_hangar_60_frames",
        "post_load_ship_open", "post_load_ship_closed", "post_load_turn_advanced",
    ))
    if loaded.get("load_end_turns_observed") != 1 or digest(path) != save["sha256"]:
        raise RuntimeError(f"Campaign reload did not preserve the source slot and complete one turn. See {reload}")
    arcade = output / "campaign-arcade.json"
    run_checked(output, "campaign-arcade", "env", "E2E5_HOST_MENU_PROBE=A", *probe,
                "--continue-after-frame", report=arcade)
    campaign_result(arcade, ("menu_probe_completed", "arcade_60_frames"))
    shutdown = output / "campaign-exit.json"
    run_checked(output, "campaign-exit", *probe, "--exit-from-menu", report=shutdown)
    campaign_result(shutdown, ("menu_exit_completed",))


def campaign_result(path: Path, markers: tuple[str, ...]) -> dict:
    result = json.loads(path.read_bytes())
    if (result.get("status") != "FIRST_SOFTWARE_FRAME_OBSERVED"
            or result.get("crashed") is not False or result.get("timed_out") is not False
            or any(result.get(marker) is not True for marker in markers)):
        raise RuntimeError(f"Campaign checkpoints did not pass. See {path}")
    return result


def stability_suite(output: Path, args) -> None:
    tools = ROOT / "tools"
    report_path = output / "stability.json"
    report = {"status": "INCOMPLETE", "hardware_executed": False, "phases": {}}

    def publish():
        report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")

    def accept(label, path, binary, markers):
        result = json.loads(path.read_bytes())
        report["phases"][label] = {"report": str(path), "sha256": digest(path)}
        publish()
        if (result.get("status", "").split(";", 1)[0] != "PASS" or
                result.get("binary_sha256") != digest(binary) or
                any(result.get(marker) is not True for marker in markers)):
            raise RuntimeError(f"Stability checkpoints did not pass. See {path}")
        return result

    publish()
    host = args.campaign_build / "original-game-host"
    route = (sys.executable, tools / "e2e515_controller_route.py", "--host-build", args.campaign_build,
             "--game-root", args.game_root, "--config-root", args.game_root, "--normal-exit")
    run_checked(output, "campaign-stability", *route, "--load-save", args.campaign_save,
                "--stability", "--stability-station", "--stability-arcade", "--advance-turns", "30",
                "--resave-name", "Стабильность кампании", "--label", output.name)
    path = ROOT / "build/e2e515" / output.name / "result.json"
    first = accept("linux_campaign_and_arcade", path, host,
                   ("normal_shutdown_verified", "map_command_actual_turn_verified",
                    "stability_save_preserved_after_arcade", "source_save_unchanged",
                    "source_configs_unchanged", "original_slots_preserved"))
    if (first["turns_advanced"] != 30 or not first["stability_station"] or
            len(first["trade_roundtrip"]) != 2 or len(first["stability_arcade_cycles"]) != 2):
        raise RuntimeError(f"Campaign stability route omitted a required action. See {path}")
    saved = Path(first["manual_save_path"])
    if digest(saved) != first["manual_save_sha256"]:
        raise RuntimeError("The campaign slot changed before reloading")
    reload_label = output.name + "-reload"
    run_checked(output, "campaign-stability-reload", *route, "--load-save", saved,
                "--expect-checkpoint", path, "--label", reload_label)
    accept("linux_campaign_reload", ROOT / "build/e2e515" / reload_label / "result.json", host,
           ("normal_shutdown_verified", "new_process_reload_verified", "checkpoint_comparison_verified",
            "source_save_unchanged", "source_configs_unchanged"))

    def windows(path):
        return subprocess.check_output(["wslpath", "-w", path], text=True).strip()

    fixture = args.battle_fixture or stage_battle_fixture(output, args.game_root)
    battle = output / "battles"
    run_checked(output, "battle-stability", args.windows_python,
                windows(tools / "matrixgame_reference_two_battles_runtime.py"),
                "--binary", windows(args.battle_binary), "--output", windows(battle),
                "--game-root", windows(args.game_root), "--fixture", windows(fixture),
                "--require-pad-checks", "--require-resource-checks")
    final = accept("windows_matrixgame", battle / "result.json", args.battle_binary,
                   ("battle_pad_verified", "battle_touch_verified", "battle_resource_cleanup_verified",
                    "campaign_cleanup", "fixture_unchanged"))
    if final["completed_battles"] != 2:
        raise RuntimeError(f"Expected two MatrixGame battles. See {battle / 'result.json'}")
    report["status"] = "PASS"
    publish()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--suite", choices=("fast", "matrixgame", "full", "battle", "stability"), default="fast")
    parser.add_argument("--sanitizers", action="store_true", help="use the sanitizer preset for fast")
    parser.add_argument("--jobs", type=int, default=min(os.cpu_count() or 1, 8))
    parser.add_argument("--hal-capture", type=Path)
    parser.add_argument("--sdk", type=Path, default=Path(os.environ.get("DEVKITPRO", "/opt/devkitpro")))
    parser.add_argument("--source-build", type=Path)
    parser.add_argument("--host-report", type=Path, help="battle: report.json from a checked host build")
    parser.add_argument("--battle-fixture", type=Path, help="battle: use an existing local map and configuration directory")
    parser.add_argument("--battle-binary", type=Path, help="stability: Windows gov-frun.exe from a checked battle build")
    parser.add_argument("--campaign-build", type=Path, help="stability: checked Linux host build directory")
    parser.add_argument("--campaign-save", type=Path, help="stability: copy of a station hangar save under build/")
    parser.add_argument("--game-root", type=Path)
    parser.add_argument("--campaign-timeout", type=int, default=180)
    reference = parser.add_mutually_exclusive_group()
    reference.add_argument("--windows-python", type=Path, help="Windows Python executable as seen from WSL")
    reference.add_argument("--windows-reference", type=Path, help="result.json from an independent Windows run")
    args = parser.parse_args()
    if args.jobs < 1 or args.campaign_timeout < 1:
        parser.error("job and timeout values must be positive")
    if args.suite == "battle":
        if os.name != "nt":
            parser.error("battle requires a native Windows Python and D3D9")
        for option, path, check in (
            ("--host-report", args.host_report, Path.is_file),
            ("--game-root", args.game_root, Path.is_dir),
        ):
            if path is None or not check(path):
                parser.error(f"battle requires a valid {option}")
        args.host_report = args.host_report.resolve()
        if args.battle_fixture:
            if not args.battle_fixture.is_dir():
                parser.error("--battle-fixture must be a directory")
            args.battle_fixture = args.battle_fixture.resolve()
        args.game_root = args.game_root.resolve()
    elif sys.platform != "linux":
        parser.error("this suite requires Linux or WSL")
    if args.sanitizers and args.suite != "fast":
        parser.error("--sanitizers selects the sanitizer preset for fast")
    if args.suite == "stability":
        for key, check in (("campaign_build", Path.is_dir), ("campaign_save", Path.is_file),
                           ("battle_binary", Path.is_file), ("windows_python", Path.is_file), ("game_root", Path.is_dir)):
            path = getattr(args, key)
            if path is None or not check(path):
                parser.error(f"stability requires a valid --{key.replace('_', '-')}")
            setattr(args, key, path.resolve())
        if not (args.campaign_build / "original-game-host").is_file():
            parser.error("--campaign-build must contain original-game-host")
        if not args.campaign_save.is_relative_to(ROOT / "build"):
            parser.error("--campaign-save must be a copy under build/")
        if args.battle_fixture is not None:
            if not args.battle_fixture.is_dir():
                parser.error("--battle-fixture must be a directory")
            args.battle_fixture = args.battle_fixture.resolve()
    if args.suite == "full":
        for option, path, kind in (
            ("--hal-capture", args.hal_capture, Path.is_dir),
            ("--sdk", args.sdk / "libnx/include", Path.is_dir),
            ("--source-build", args.source_build, Path.is_file),
            ("--game-root", args.game_root, Path.is_dir),
            ("--windows-reference or --windows-python", args.windows_reference or args.windows_python, Path.is_file),
        ):
            if path is None or not kind(path):
                parser.error(f"full requires a valid {option}")
        for key in ("hal_capture", "sdk", "source_build", "game_root", "windows_python", "windows_reference"):
            path = getattr(args, key)
            if path is not None:
                setattr(args, key, path.resolve())
        from renderer_profile_report import capture_inputs
        try:
            capture_inputs(args.hal_capture)
        except (OSError, ValueError) as error:
            parser.error(f"invalid --hal-capture: {error}")

    run_root = ROOT / "build/checks/runs"
    run_root.mkdir(parents=True, exist_ok=True)
    output = Path(tempfile.mkdtemp(prefix=f"{args.suite}-", dir=run_root))
    print(f"Evidence directory: {output}", flush=True)
    try:
        if args.suite == "battle":
            windows_battle_suite(output, args)
        if args.suite == "stability":
            stability_suite(output, args)
        if args.suite in ("fast", "full"):
            host_suite(output, "host-sanitizers" if args.sanitizers else "host-fast", args.jobs)
        if args.suite in ("matrixgame", "full"):
            matrixgame_suite(output, ROOT / "build/checks/matrixgame-sanitizers", args.jobs, args.sdk)
        if args.suite == "full":
            host_suite(output, "host-sanitizers", args.jobs)
            run_checked(output, "render-replay", "bash", ROOT / "tools/check_renderer.sh",
                        args.hal_capture, args.sdk, output / "renderer")
            windows_references(output, args)
            campaign(output, args)
    except (OSError, RuntimeError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    print(f"PASS: {args.suite}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
