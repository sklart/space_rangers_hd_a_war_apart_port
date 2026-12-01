// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "native_state_layout.hpp"

#include <initializer_list>

namespace srhd_awa::matrixgame::rangers_canvas {

struct RegisterValue {
    std::uint32_t id, value;
};

template<std::size_t N>
consteval auto CanvasRegisters(const std::array<platform3g::NativeStateWord, N>& defaults,
                               std::initializer_list<RegisterValue> overrides) {
    std::array<RegisterValue, N> values{};
    for (std::size_t i = 0; i < N; ++i) values[i] = {defaults[i].id, defaults[i].initial};
    for (const auto& override_value : overrides) {
        std::size_t i = 0;
        while (i < N && values[i].id != override_value.id) ++i;
        if (i == N) throw "unknown canvas register";
        values[i].value = override_value.value;
    }
    return values;
}

inline constexpr auto CanvasRaster = CanvasRegisters(platform3g::NativeRenderWords,
    {{7, 0}, {14, 0}, {22, 1}, {27, 0}, {28, 0}, {137, 0}, {141, 0}, {52, 0}});

inline constexpr auto CanvasSampler = CanvasRegisters(platform3g::NativeSamplerWords,
    {{1, 3}, {2, 3}, {5, 1}, {6, 1}, {7, 0}});

}  // namespace srhd_awa::matrixgame::rangers_canvas
