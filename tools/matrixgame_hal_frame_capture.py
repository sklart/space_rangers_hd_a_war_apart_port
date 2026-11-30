"""Capture ordered D3D9 draws in the existing two-battle Windows reference."""
import argparse
from bisect import bisect_right
from collections import Counter, defaultdict
import csv
import json
import os
import re
import struct
import subprocess
from pathlib import Path

from matrixgame_windows_host_env import environment


ROOT = Path(__file__).resolve().parents[1]
REFERENCE = ROOT / "build/matrixgame/windows-reference-rebuild-20261123"
PRIOR = REFERENCE / "gov-frun-two-link"
OUT = ROOT / "build/matrixgame/e2e516-v31-validation/hal-capture-ranges"


def summarize(directory):
    mapping = (directory / "hal-frame-trace.map").read_text(encoding="utf-8", errors="replace")
    base = int(re.search(r"Preferred load address is ([\da-f]+)", mapping)[1], 16)
    symbols = [(int(address, 16) - base, name) for name, address in
               re.findall(r"^ 0001:[\da-f]+ +([^ ]+) +([\da-f]+) f ", mapping, re.M)]
    symbols.sort()
    addresses = [address for address, _ in symbols]
    groups = (
        ("robot", ("@CMatrixRobot",)), ("building", ("@CMatrixBuilding", "@CMatrixTurret")),
        ("terrain", ("?DrawLandscape",)), ("water", ("?DrawWater",)),
        ("shadow", ("?DrawShadows", "@CMatrixShadow")),
        ("minimap", ("@CMatrixMinimap", "@CMinimap")),
        ("ui", ("@CInterface", "@CIFace", "@CIFaceElement")),
        ("effect", ("DrawEffects", "@CMatrixEffect")),
        ("objects", ("?DrawObjects",)),
    )

    def category(draw):
        names = []
        for i in range(14):
            rva = int(draw[f"rva{i}"])
            offset = bisect_right(addresses, rva - 1) - 1
            if 0 <= offset and rva <= addresses[-1]:
                names.append(symbols[offset][1])
        for group, tokens in groups:
            if any(token in name for name in names for token in tokens):
                return group
        return "other"

    result = {}
    for capture in sorted(directory.glob("draw-order-*.csv")):
        index = capture.stem.removeprefix("draw-order-")
        states = (directory / f"draw-states-{index}.bin").read_bytes()
        magic, version, size, count = struct.unpack_from("<4I", states)
        assert (magic, version, size) == (0x3647524d, 1, 2808)
        assert len(states) == 16 + count * (size + 8)
        stage_offset = (8 + 103 + 8 * 13) * 4
        material_offset = stage_offset + 8 * 36 + 11 * 64 + 24
        kinds = Counter()
        geometry_by_group = defaultdict(Counter)
        material_by_group = {}
        geometry = Counter()
        stages = Counter()
        batch_candidates = 0
        previous = None
        target_changes = 0
        previous_target = None
        with capture.open(newline="") as stream:
            for draw in csv.DictReader(stream):
                group = category(draw)
                kinds[group] += 1
                state_id = int(draw["state"])
                state_offset = 16 + state_id * (size + 8)
                ops = [struct.unpack_from("<I", states, state_offset + stage_offset + stage * 36)[0]
                       for stage in range(8)]
                stages[next((i for i, op in enumerate(ops) if op == 1), 8)] += 1
                target = draw["target"]
                target_changes += previous_target is not None and target != previous_target
                previous_target = target
                textures = tuple(draw[f"texture{i}"] for i in range(8))
                key = (draw["state"], target, *textures)
                batch_candidates += key == previous and draw["topology"] == "4"
                previous = key
                primitives, topology = int(draw["primitives"]), int(draw["topology"])
                elements = (primitives, 2 * primitives, primitives + 1, 3 * primitives,
                            primitives + 2, primitives + 2)[topology - 1]
                indexed = draw["indexed"] == "1"
                metrics = geometry_by_group[group]
                metrics["declared_vertices"] += int(draw.get("vertices", "0")) if indexed else elements
                metrics["indices"] += elements if indexed else 0
                material = (states[state_offset + stage_offset:state_offset + stage_offset + 8 * 36],
                            states[state_offset + material_offset:state_offset + material_offset + 68], textures)
                metrics["stage_material_texture_changes"] += group in material_by_group and material_by_group[group] != material
                material_by_group[group] = material
                if draw.get("vb") not in (None, "0"):
                    source_key = tuple(draw[field] for field in (
                        "vb", "v_version", "ib", "i_version", "offset", "stride", "base",
                        "minimum", "vertices", "first_index", "primitives", "topology", "fvf",
                    ))
                    geometry[source_key] += 1
        assert sum(kinds.values()) == sum(struct.unpack_from("<Q", states, 16 + i * (size + 8) + size)[0]
                                          for i in range(count))
        result[capture.name] = {
            "draws": sum(kinds.values()), "category_by_stack": dict(kinds),
            "geometry_and_material_by_category": {group: dict(metrics) for group, metrics in geometry_by_group.items()},
            "active_color_stages": dict(stages), "target_changes": target_changes,
            "consecutive_triangle_lists_same_state_and_textures": batch_candidates,
            "draws_with_staging_range": sum(geometry.values()),
            "repeated_staging_geometry": sum(hits - 1 for hits in geometry.values()),
        }
    assert result
    (directory / "summary.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--summarize", type=Path, help="summarize an existing ordered capture")
    parser.add_argument("--output", type=Path, default=OUT, help="new capture directory")
    args = parser.parse_args()
    if args.summarize:
        summarize(args.summarize)
        return
    out = args.output.resolve()
    out.mkdir(parents=True)
    env = environment(out)
    env.update(
        SDL_AUDIODRIVER="dummy",
        SDL_VIDEODRIVER="windows",
        MATRIXGAME_DRAW_AUDIT_OUTPUT=str(out),
        MATRIXGAME_DRAW_AUDIT_ORDERED="1",
    )
    env["PATH"] = os.pathsep.join(map(str, (
        REFERENCE / "deps/sdl2/SDL2-2.30.11/lib/x64",
        REFERENCE / "deps/d3dx/build/native/release/bin/x64",
        env["PATH"],
    )))
    steps = json.loads((PRIOR / "result.json").read_text())["commands"]

    def run(label, command, cwd=ROOT):
        with (out / f"{label}.log").open("w", encoding="utf-8") as log:
            subprocess.run(command, env=env, cwd=cwd, stdout=log, stderr=subprocess.STDOUT, check=True)

    source = out / "campaign_frun_two.cpp"
    body = (PRIOR / source.name).read_text(encoding="utf-8")
    original = " void Draw(CForm& form)override{form.Draw();++draws;}"
    assert body.count(original) == 1
    body = body.replace(original, """ void Draw(CForm& form)override{
     if (draws == 10 || draws == 60) {
         matrixgame_draw_audit::Session capture(platform3g::ReadyDevice());
         form.Draw();
         capture.Finish();
     } else {
         form.Draw();
     }
     ++draws;
 }
""")
    source.write_text('#include "matrixgame_actual_draw_audit.hpp"\n' + body, encoding="utf-8")

    def compile_source(path, obj):
        args = next(s for s in steps if s["label"] == "compile")["command"][:]
        args.insert(1, "/I" + str(ROOT / "tests"))
        args[args.index("/c") + 1] = str(path)
        args = ["/Fo" + str(obj) if arg.startswith("/Fo") else arg for arg in args]
        run("compile-" + path.stem, args)

    driver_obj = out / "campaign_frun_two.obj"
    audit_obj = out / "draw_audit.obj"
    compile_source(source, driver_obj)
    compile_source(ROOT / "tests/matrixgame_actual_draw_windows.cpp", audit_obj)
    backend_objects = []
    for name in ("map_device_backend", "shadow_texture_backend", "debug_font_backend"):
        obj = out / (name + ".obj")
        compile_source(ROOT / "port/matrixgame/native-engine" / (name + ".cpp"), obj)
        backend_objects.append(obj)
    rsp = out / "link.rsp"
    items = (PRIOR / rsp.name).read_text(encoding="utf-8").splitlines()
    original_obj = str(PRIOR / driver_obj.name)
    assert sum(item.strip('"') == original_obj for item in items) == 1
    items = [f'"{driver_obj}"' if item.strip('"') == original_obj else item for item in items]
    items.extend(f'"{obj}"' for obj in (audit_obj, *backend_objects))
    rsp.write_text("\n".join(items), encoding="utf-8")
    exe = out / "hal-frame-trace.exe"
    link = next(s for s in steps if s["label"] == "link")["command"]
    link = ["@" + str(rsp) if arg.startswith("@") else "/Fe" + str(exe) if arg.startswith("/Fe") else arg for arg in link]
    link.append("/MAP:" + str(out / "hal-frame-trace.map"))
    run("link", link)

    output = out / "private-output"
    output.mkdir()
    run("runtime", [exe, output, ROOT / "windows/Space Rangers HD A War Apart",
                    REFERENCE / "gov-frun-runtime-1/native-input"], out)
    log = (out / "runtime.log").read_text(encoding="utf-8", errors="replace")
    assert log.count("original_Gov_history=PASS actual_statistics=PASS") == 2
    assert log.count("ACTUAL_MAP_NATIVE_STATE draws=") == 4
    captures = sorted(out.glob("draw-order-*.csv"))
    assert len(captures) == 4
    for path in captures:
        with path.open(newline="") as capture:
            print(path.name, sum(1 for _ in csv.DictReader(capture)), "draw")
    summarize(out)


if __name__ == "__main__":
    main()
