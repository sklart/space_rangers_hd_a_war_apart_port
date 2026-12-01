// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstdint>

#ifdef __SWITCH__
#include "../../switch/platform/clock.hpp"
#else
#include <chrono>
#endif

namespace srhd_awa::matrixgame::profile_clock {

#ifdef __SWITCH__
using Timestamp = std::uint64_t;

inline Timestamp Now() noexcept { return platform::clock::Counter(); }

inline bool HasElapsedMilliseconds(Timestamp begin, Timestamp end, std::uint64_t milliseconds) noexcept {
    return end - begin >= platform::clock::NanosecondsToCounter(milliseconds * 1'000'000);
}

inline std::uint64_t ElapsedMicroseconds(Timestamp begin, Timestamp end) noexcept {
    return platform::clock::CounterToNanoseconds(end - begin) / 1000;
}
#else
using Timestamp = std::chrono::steady_clock::time_point;

inline Timestamp Now() noexcept { return std::chrono::steady_clock::now(); }

inline bool HasElapsedMilliseconds(Timestamp begin, Timestamp end, std::uint64_t milliseconds) noexcept {
    return end - begin >= std::chrono::milliseconds(milliseconds);
}

inline std::uint64_t ElapsedMicroseconds(Timestamp begin, Timestamp end) noexcept {
    return std::chrono::duration_cast<std::chrono::microseconds>(end - begin).count();
}
#endif

}  // namespace srhd_awa::matrixgame::profile_clock
