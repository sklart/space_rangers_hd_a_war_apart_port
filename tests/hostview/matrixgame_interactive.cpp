// SPDX-License-Identifier: GPL-2.0-or-later
#include "matrixgame_interactive.hpp"
#include "hostview/windows_battle_loop.hpp"
#include <array>

void CaptureHostViewBattleFrame();
unsigned HostViewBattleFrameCount();
std::array<std::size_t, 4> ReadReferenceProcessResources();

namespace srhd_awa::hostview {
void play_battle(void* window, void (*enter)(void*), void* context) {
    auto backend = MakeWindowsBattleLoop(window, {
        .capture_frame = &CaptureHostViewBattleFrame,
        .frame_count = &HostViewBattleFrameCount,
        .working_set_kib = [] { return ReadReferenceProcessResources()[0]; },
    });
    matrixgame::native_loop::Scope binding(*backend);
    enter(context);
}
}
