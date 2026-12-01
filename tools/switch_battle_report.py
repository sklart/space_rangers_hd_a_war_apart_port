#!/usr/bin/env python3
"""Compare matched battle windows from two runs of a Switch Benchmark package."""

import argparse
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import re
import statistics

from renderer_profile_report import write_json


START_PREFIX = "[APPLICATION] level=Info version="
START = re.compile(
    r"\[APPLICATION\] level=Info version=(?P<version>\S+) git=(?P<git>\S+) dirty=(?P<dirty>[01]) "
    r"build_id=(?P<build_id>[0-9a-f]{40}) run_id=(?P<run_id>\S+) profile=(?P<profile>\S+) "
    r"renderer_profile=(?P<renderer_profile>\S+) logs=.+"
)
BATTLE_START = "[MATRIXGAME] level=Info event=battle_loop_started"
BATTLE_END = "[MATRIXGAME] level=Info event=battle_loop_finished"
BATTLE_INTERRUPTED = "[MATRIXGAME] level=Error event=battle_loop_interrupted"
REQUESTED_MASK = re.compile(r"\[MATRIX_OPT\] requested_battle_mask=(\d+)")
ACTIVE_MASK = re.compile(r"\[MATRIX_OPT\] battle_mask=(\d+) requested_battle_mask=(\d+)")
GPU_PREFIX = "[MATRIX_GPU] "
GPU_KEYS = ("frames", "window_ms", "draws", "submissions",
            "draw_cpu_us", "decode_us", "encode_us", "batch_wait_us",
            "present_wait_us", "acquire_wait_us")
PROFILES = ("benchmark-reference", "release")
MAX_COUNTER = (1 << 64) - 1


@dataclass
class Run:
    identity: dict[str, str]
    log_name: str
    log_sha256: str
    lines: list[str]


def read_runs(log: Path) -> list[Run]:
    data = log.read_bytes()
    checksum = hashlib.sha256(data).hexdigest()
    runs = []
    for line in data.decode("utf-8-sig", errors="replace").splitlines():
        if line.startswith(START_PREFIX):
            match = START.fullmatch(line)
            if not match:
                raise ValueError(f"Unrecognized application identity: {log}")
            runs.append(Run(match.groupdict(), log.name, checksum, []))
        elif runs:
            runs[-1].lines.append(line)
    return runs


def select_run(runs: list[Run], build_id: str, renderer_profile: str, run_id: str | None) -> Run:
    matches = [
        run for run in runs
        if run.identity["profile"] == "benchmark"
        and run.identity["build_id"] == build_id
        and run.identity["renderer_profile"] == renderer_profile
        and (run_id is None or run.identity["run_id"] == run_id)
    ]
    if not matches:
        raise ValueError(f"No {renderer_profile} run for Benchmark Build ID {build_id}")
    if len(matches) != 1:
        ids = ", ".join(run.identity["run_id"] for run in matches)
        option = "--reference-run" if renderer_profile == "benchmark-reference" else "--release-run"
        raise ValueError(f"Multiple {renderer_profile} runs: {ids}. Select one with {option}.")
    return matches[0]


def gpu_window(line: str) -> dict[str, int]:
    fields = {}
    for token in line.removeprefix(GPU_PREFIX).split():
        key, sep, digits = token.partition("=")
        if (not sep or not key or not re.fullmatch(r"[0-9]{1,20}", digits)
                or int(digits) > MAX_COUNTER or key in fields):
            raise ValueError(f"Malformed GPU window: {line}")
        fields[key] = int(digits)
    if any(key not in fields for key in GPU_KEYS) or fields["frames"] <= 0 or fields["window_ms"] < 5000:
        raise ValueError(f"Incomplete GPU window: {line}")
    return {key: fields[key] for key in GPU_KEYS}


def read_battle(run: Run, number: int) -> tuple[int, list[dict[str, int]]]:
    requested = []
    active = None
    battle = 0
    start = None
    for offset, line in enumerate(run.lines):
        if battle == 0 and (match := REQUESTED_MASK.fullmatch(line)):
            requested.append(int(match[1]))
        elif line == BATTLE_START:
            if start is not None:
                raise ValueError(f"Nested battle boundaries in run {run.identity['run_id']}")
            start = offset + 1
            battle += 1
        elif line in (BATTLE_END, BATTLE_INTERRUPTED):
            if start is None:
                raise ValueError(f"Battle end without start in run {run.identity['run_id']}")
            if battle == number:
                if line == BATTLE_INTERRUPTED:
                    raise ValueError(f"Battle {number} was interrupted in run {run.identity['run_id']}")
                active = run.lines[start:offset]
                break
            start = None
    if active is None:
        raise ValueError(f"No completed battle {number} in run {run.identity['run_id']}")
    masks = []
    windows = []
    for line in active:
        if match := ACTIVE_MASK.fullmatch(line):
            masks.append(tuple(map(int, match.groups())))
        elif line.startswith(GPU_PREFIX):
            if not masks:
                raise ValueError(f"GPU window before active profile confirmation in run {run.identity['run_id']}")
            windows.append(gpu_window(line))
    if len(requested) != 1 or masks != [(requested[0], requested[0])] or requested[0] == 0:
        raise ValueError(f"Requested and effective optimization masks could not be matched in run {run.identity['run_id']}")
    if not windows:
        raise ValueError(f"No full GPU windows in battle {number} in run {run.identity['run_id']}")
    return requested[0], windows


def summarize(windows: list[dict[str, int]]) -> dict:
    totals = {key: sum(window[key] for window in windows) for key in GPU_KEYS}
    return {
        "window_count": len(windows),
        "aggregate_fps": 1000 * totals["frames"] / totals["window_ms"],
        "median_window_fps": statistics.median(1000 * window["frames"] / window["window_ms"] for window in windows),
        "totals": totals,
        "per_frame": {key: totals[key] / totals["frames"] for key in GPU_KEYS[2:]},
        "windows": windows,
    }


def compare(manifest: Path, logs: list[Path], scenario: str, battle: int,
            windows: int | None, run_ids: tuple[str | None, str | None]) -> dict:
    manifest_bytes = manifest.read_bytes()
    package = json.loads(manifest_bytes)
    if not isinstance(package, dict) or package.get("profile") != "benchmark":
        raise ValueError("A Benchmark package manifest is required")
    build_id, nro_sha = package.get("build_id"), package.get("nro_sha256")
    if not (isinstance(build_id, str) and re.fullmatch(r"[0-9a-f]{40}", build_id)
            and isinstance(nro_sha, str) and re.fullmatch(r"[0-9a-f]{64}", nro_sha)):
        raise ValueError("Benchmark manifest lacks a valid Build ID or NRO SHA-256")
    if not scenario.strip() or battle < 1 or (windows is not None and windows < 1):
        raise ValueError("Supply the shared scenario and positive battle/window numbers")
    runs = [run for log in dict.fromkeys(log.resolve() for log in logs) for run in read_runs(log)]
    selected = [select_run(runs, build_id, profile, run_id) for profile, run_id in zip(PROFILES, run_ids, strict=True)]
    if selected[0].identity["run_id"] == selected[1].identity["run_id"]:
        raise ValueError("Reference and Release must come from distinct runs")
    samples = [read_battle(run, battle) for run in selected]
    if samples[0][0] == samples[1][0]:
        raise ValueError("Both runs actually used the same optimization mask")
    counts = [len(frames) for _, frames in samples]
    if windows is None and counts[0] != counts[1]:
        raise ValueError(f"Window counts differ ({counts[0]} and {counts[1]}); select an explicit common prefix with --windows")
    if windows is not None and windows > min(counts):
        raise ValueError(f"Requested {windows} windows but only {min(counts)} are available in both runs")

    profiles = {}
    for run, (mask, frames) in zip(selected, samples, strict=True):
        profiles[run.identity["renderer_profile"]] = {
            "run": run.identity, "log_name": run.log_name, "log_sha256": run.log_sha256,
            "optimization_mask": mask, "available_windows": len(frames),
            **summarize(frames[:windows]),
        }
    reference, release = (profiles[profile]["aggregate_fps"] for profile in PROFILES)
    return {
        "scope": "A/B calculation from supplied logs; scenario equivalence supplied by the tester",
        "scenario": scenario.strip(), "battle": battle,
        "build_id": build_id, "manifest_sha256": hashlib.sha256(manifest_bytes).hexdigest(),
        "nro_sha256_from_manifest": nro_sha, "profiles": profiles,
        "aggregate_fps_delta": release - reference,
        "aggregate_fps_change_percent": 100 * (release / reference - 1),
    }


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--log", type=Path, action="append", required=True, help="Benchmark stderr.log; repeat for separate files")
    parser.add_argument("--scenario", required=True, help="Shared save, scene, settings and Switch operating mode")
    parser.add_argument("--battle", type=int, default=1)
    parser.add_argument("--windows", type=int, help="Compare the first N full windows of both selected battles")
    parser.add_argument("--reference-run")
    parser.add_argument("--release-run")
    parser.add_argument("--output", type=Path, required=True, help="Path for a new JSON report")
    args = parser.parse_args()
    try:
        result = compare(args.manifest, args.log, args.scenario, args.battle,
                         args.windows, (args.reference_run, args.release_run))
        write_json(args.output, result)
    except (OSError, ValueError) as error:
        parser.exit(1, f"Switch battle comparison stopped: {error}\n")
    for profile, metrics in result["profiles"].items():
        print(f"{profile}: {metrics['aggregate_fps']:.2f} FPS ({metrics['window_count']} windows)")
    print(f"Release change: {result['aggregate_fps_change_percent']:+.2f}%")


if __name__ == "__main__":
    main()
