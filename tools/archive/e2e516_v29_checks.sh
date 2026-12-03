#!/usr/bin/env bash
set -euo pipefail
cd /mnt/d/repos/space_rangers_hd_a_war_apart_port
out=$(mktemp -d build/matrixgame/optimization-checks.XXXXXX)
tests=(sampler_omission sampler_set_cache image_set_cache weak_resource_cache command_state_cache gpu_upload_arena vertex_marks vertex_scratch staging_draw native_command_memory batch_flush_policy uniform_packet_exact target_owners)
if (($#)); then tests=("$@"); fi
for test in "${tests[@]}"; do
  includes=(-Iport/matrixgame/native-engine -Iport/matrixgame/native-core -Iport/matrixgame/deko -I/mnt/c/devkitPro/libnx/include)
  src=("tests/test_matrixgame_${test}.cpp")
  if [[ $test == staging_draw ]]; then src+=(port/matrixgame/native-core/buffer_resources.cpp); fi
  g++ -std=c++20 -O1 -g -UNDEBUG -fno-pie -no-pie -fsanitize=address,undefined -fno-omit-frame-pointer "${includes[@]}" "${src[@]}" -o "$out/${test}-host"
  "$out/${test}-host"
  aarch64-linux-gnu-g++ -std=c++20 -O1 -g -UNDEBUG -fno-pie -no-pie "${includes[@]}" "${src[@]}" -o "$out/${test}-arm"
  qemu-aarch64 -L /usr/aarch64-linux-gnu "$out/${test}-arm"
done
