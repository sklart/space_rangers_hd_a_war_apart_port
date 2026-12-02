// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace srhd_awa::platform::pcm_samples {

inline constexpr std::uint32_t MaxRate = 192000;

inline constexpr std::size_t FrameBytes(std::uint32_t channels, std::uint32_t bits) noexcept {
    return (channels == 1 || channels == 2) && (bits == 8 || bits == 16)
        ? channels * (bits / 8) : 0;
}

inline float Read(const std::uint8_t* sample, std::uint8_t bits) noexcept {
    if (bits == 8) return (static_cast<int>(sample[0]) - 128) / 128.0f;
    const auto word = static_cast<std::uint16_t>(sample[0]) |
        (static_cast<std::uint16_t>(sample[1]) << 8);
    return static_cast<std::int16_t>(word) / 32768.0f;
}

inline std::int16_t ToS16(float value) noexcept {
    const float limited = std::clamp(value, -1.0f, 1.0f);
    return static_cast<std::int16_t>(std::lround(limited < 0.0f ?
        limited * 32768.0f : limited * 32767.0f));
}

inline float UnitGain(float value) noexcept {
    return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0.0f;
}

} // namespace srhd_awa::platform::pcm_samples
