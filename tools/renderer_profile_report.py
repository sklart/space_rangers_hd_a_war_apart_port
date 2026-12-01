#!/usr/bin/env python3
"""Verify and summarize the paired renderer replay on one capture."""

import argparse
import hashlib
import json
from pathlib import Path
import re


ARCHITECTURES = ("host", "arm64")
METRICS = ("image_sets", "image_descriptors", "sampler_sets", "color_commands",
           "depth_binds", "stencil_updates")
ADDRESS_DEPENDENT = {"image_sets", "image_descriptors"}
ORDER_GEOMETRY_COLUMNS = (
    "state", "topology", "indexed", "primitives", "stride", "fvf", "target", "index_format",
    "vb", "v_version", "ib", "i_version", "offset", "base", "minimum", "vertices", "first_index",
)
MASKS = re.compile(r"HAL_PROFILE_MASKS reference=(\d+) release=(\d+)")
FRAME = re.compile(r"HAL_PROFILE_COMPARISON draws=(\d+)" + "".join(
    rf" {metric}=(\d+)->(\d+)" for metric in METRICS) + r" MODEL_350_DRAWS_PER_LIST")
REPLAY = re.compile(r"actual HAL map state replay draws=(\d+) unique=(\d+) failures=0 CPU_ONLY NO_DEKO_GPU NO_SWITCH_HARDWARE")


def digest(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def capture_inputs(capture: Path) -> list[dict]:
    states = sorted(capture.glob("draw-states-*.bin"))
    orders = {path.name: path for path in capture.glob("draw-order-*.csv")}
    if not states:
        raise ValueError(f"No draw-state capture in {capture}")
    inputs = []
    for state in states:
        scene = state.name.removeprefix("draw-states-").removesuffix(".bin")
        order = orders.pop(f"draw-order-{scene}.csv", None)
        if order is None:
            raise ValueError(f"No paired draw order for {state.name}")
        with order.open(encoding="utf-8", newline="") as stream:
            columns = stream.readline().rstrip("\r\n").split(",")
            if tuple(columns[:len(ORDER_GEOMETRY_COLUMNS)]) != ORDER_GEOMETRY_COLUMNS:
                raise ValueError(f"Missing or reordered geometry columns in {order.name}")
            draws = sum(1 for _ in stream)
        if draws == 0:
            raise ValueError(f"Empty draw order: {order.name}")
        inputs.append({"scene": scene, "draws": draws, "inputs": {
            state.name: digest(state),
            order.name: digest(order),
        }})
    if orders:
        raise ValueError(f"No paired draw states for {sorted(orders)[0]}")
    return inputs


def replay_results(directory: Path, inputs: list[dict]) -> dict:
    log = directory / "draw-replay.log"
    lines = log.read_text(encoding="utf-8").splitlines()
    masks = []
    observations = []
    replays = []
    for line in lines:
        if match := MASKS.fullmatch(line):
            masks.append(tuple(map(int, match.groups())))
        elif match := FRAME.fullmatch(line):
            draws, *values = map(int, match.groups())
            observations.append((draws, dict(zip(METRICS, zip(values[::2], values[1::2]), strict=True))))
        elif match := REPLAY.fullmatch(line):
            replays.append(tuple(map(int, match.groups())))
    expected_draws = sum(frame["draws"] for frame in inputs)
    if (len(masks) != 1 or len(observations) != len(inputs) or len(replays) != 1
            or replays[0][0] != expected_draws or replays[0][1] == 0):
        raise ValueError(f"Incomplete or ambiguous model results: {log}")
    scenes = []
    totals = {metric: [0, 0] for metric in METRICS}
    for frame, (draws, metrics) in zip(inputs, observations, strict=True):
        if draws != frame["draws"]:
            raise ValueError(f"Draw count differs for scene {frame['scene']}: {log}")
        for metric, (reference, release) in metrics.items():
            totals[metric][0] += reference
            totals[metric][1] += release
        scenes.append({"scene": frame["scene"], "draws": draws, "counters": metrics})
    for metric, (reference, release) in totals.items():
        if release > reference or (metric == "depth_binds" and release != reference):
            raise ValueError(f"Unexpected {metric} change {reference} -> {release}: {log}")
    return {
        "masks": dict(zip(("benchmark-reference", "release"), masks[0], strict=True)),
        "scenes": scenes,
        "totals": totals,
        "log_sha256": digest(log),
        "executable_sha256": digest(directory / "draw-replay"),
    }


def comparison(capture: Path, output: Path, original_inputs: list[dict]) -> dict:
    if capture_inputs(capture) != original_inputs:
        raise ValueError("HAL capture changed during replay")
    results = {arch: replay_results(output / arch, original_inputs) for arch in ARCHITECTURES}
    host, arm = (results[arch] for arch in ARCHITECTURES)
    if host["masks"] != arm["masks"]:
        raise ValueError("Host and ARM64 replay used different profile masks")
    for host_frame, arm_frame in zip(host["scenes"], arm["scenes"], strict=True):
        for name in METRICS:
            a, b = host_frame["counters"][name], arm_frame["counters"][name]
            if a[0] != b[0] or (name not in ADDRESS_DEPENDENT and a[1] != b[1]):
                raise ValueError(f"Host and ARM64 disagree on {name} in scene {host_frame['scene']}")
    return {"scope": "CPU model with fixed 350-draw recording boundaries; hardware pending",
            "profiles": ["benchmark-reference", "release"],
            "capture": original_inputs,
            "address_dependent_release_counters": sorted(ADDRESS_DEPENDENT),
            "architectures": results}


def write_json(path: Path, value) -> None:
    with path.open("x", encoding="utf-8") as stream:
        json.dump(value, stream, indent=2)
        stream.write("\n")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--capture", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--prepare", action="store_true", help="Record input hashes before either replay")
    args = parser.parse_args()
    manifest = args.output / "capture-inputs.json"
    try:
        if args.prepare:
            write_json(manifest, capture_inputs(args.capture))
        else:
            evidence = comparison(args.capture, args.output, json.loads(manifest.read_bytes()))
            write_json(args.output / "profile-comparison.json", evidence)
    except (OSError, ValueError) as error:
        parser.exit(1, f"Renderer comparison stopped: {error}\n")


if __name__ == "__main__":
    main()
