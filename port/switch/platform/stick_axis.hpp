// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <cstdint>

namespace srhd_awa::platform::stick_axis {

inline constexpr int Maximum = 32767;

inline constexpr std::int64_t Magnitude(std::int32_t value) noexcept {
    const auto wide = static_cast<std::int64_t>(value);
    return wide < 0 ? -wide : wide;
}

inline constexpr bool OutsideDeadzone(std::int32_t x, std::int32_t y, int deadzone) noexcept {
    return Magnitude(x) > deadzone || Magnitude(y) > deadzone;
}

// Keep the arithmetic in the precision selected by the mode. The battle
// pointer preserves its raw response at the negative hardware endpoint.
template<class Real, bool Bounded = true>
inline constexpr Real Deflection(std::int32_t value, int deadzone) noexcept {
    auto magnitude = Magnitude(value);
    if constexpr (Bounded) magnitude = std::min<std::int64_t>(Maximum, magnitude);
    if (magnitude <= deadzone) return Real{0};
    return static_cast<Real>(magnitude - deadzone) / static_cast<Real>(Maximum - deadzone);
}

}  // namespace srhd_awa::platform::stick_axis
