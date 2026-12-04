// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "native_loop.hpp"
#include "input_platform.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>

namespace srhd_awa::hostview {
struct WindowsBattleHooks {
    void (*capture_frame)(){};
    unsigned (*frame_count)(){};
    std::size_t (*working_set_kib)(){};
    platform::input_platform::RawInput (*read_scenario)(std::uint64_t& revision, std::uint64_t& sequence){};
    void (*acknowledge_scenario)(std::uint64_t revision){};
    bool campaign_window{};
};

std::unique_ptr<matrixgame::native_loop::Backend> MakeWindowsBattleLoop(
    void* window, WindowsBattleHooks hooks);
}
