#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C

if [[ $# -lt 2 || $# -gt 3 || ! -d $1 || ! -d $2/libnx/include ]]; then
    printf 'Usage: bash tools/check_renderer.sh HAL_CAPTURE_DIR DEVKITPRO [OUTPUT_DIR]\n' >&2
    exit 2
fi

trace=$(realpath -- "$1")
sdk=$(realpath -- "$2")
output_root=${3:+$(realpath -m -- "$3")}
cd "$(dirname "$0")/.."
if [[ -z $output_root ]]; then
    mkdir -p build/checks
    output_root=$(mktemp -d build/checks/renderer-XXXXXX)
fi
mkdir -p "$output_root"
printf 'Evidence directory: %s\n' "$output_root"
shopt -s nullglob
states=("$trace"/draw-states-*.bin)
order=("$trace"/draw-order-*.csv)
python3 tools/renderer_profile_report.py --capture "$trace" --output "$output_root" --prepare
sha256sum -- "${states[@]}" "${order[@]}"

includes=(-Itests -Iport/matrixgame/native-engine -Iport/matrixgame/deko -Iport/matrixgame/native-core
          "-I$sdk/libnx/include")
for architecture in host arm64; do
    output="$output_root/$architecture"
    mkdir -p "$output"
    if [[ $architecture == host ]]; then
        compiler=g++
        flags=(-no-pie -fsanitize=address,undefined)
        runner=()
    else
        compiler=aarch64-linux-gnu-g++
        flags=(-fsanitize=undefined -fno-sanitize=vptr)
        runner=(qemu-aarch64 -L /usr/aarch64-linux-gnu)
    fi
    compile=("$compiler" -std=c++20 -O1 -g -fno-sanitize-recover=all "${flags[@]}" "${includes[@]}")
    "${compile[@]}" -c port/matrixgame/native-core/buffer_resources.cpp -o "$output/buffer-resources.o"
    "${compile[@]}" tests/rendering/test_matrixgame_actual_draw_replay.cpp \
        port/matrixgame/native-engine/native_device_state.cpp port/matrixgame/deko/fixed_vertex.cpp \
        port/matrixgame/deko/material_combiner.cpp "$output/buffer-resources.o" -o "$output/draw-replay"
    "${runner[@]}" "$output/draw-replay" "${states[@]}" | tee "$output/draw-replay.log"

    for test in command_state_cache gpu_upload_arena image_set_cache staging_draw \
                material_uniform_packet uniform_packet_exact deferred_batch; do
        objects=()
        args=()
        if [[ $test == staging_draw ]]; then
            objects+=("$output/buffer-resources.o")
        elif [[ $test == deferred_batch ]]; then
            args+=("${order[@]}")
        fi
        "${compile[@]}" "tests/test_matrixgame_$test.cpp" "${objects[@]}" -o "$output/$test"
        "${runner[@]}" "$output/$test" "${args[@]}" | tee "$output/$test.log"
    done
done
python3 tools/renderer_profile_report.py --capture "$trace" --output "$output_root"
