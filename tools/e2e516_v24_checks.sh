#!/usr/bin/env bash
set -euo pipefail
cd /mnt/d/repos/space_rangers_hd_a_war_apart_port
out=build/matrixgame/v24-checks
mkdir -p "$out"
for test in camera_motion touch_gesture batch_flush_policy; do
  files=("tests/test_matrixgame_${test}.cpp")
  if [[ "$test" != batch_flush_policy ]]; then files+=(port/matrixgame/native-engine/native_input.cpp); fi
  includes=(-Iport/matrixgame/native-engine -Iport/matrixgame/native-core -Iport/matrixgame/deko)
  g++ -std=c++20 -O1 -g -UNDEBUG -fno-pie -no-pie -fsanitize=address,undefined -fno-omit-frame-pointer "${includes[@]}" "${files[@]}" -o "$out/${test}-host"
  "$out/${test}-host"
  aarch64-linux-gnu-g++ -std=c++20 -O1 -g -UNDEBUG -fno-pie -no-pie "${includes[@]}" "${files[@]}" -o "$out/${test}-arm"
  qemu-aarch64 -L /usr/aarch64-linux-gnu "$out/${test}-arm"
done
