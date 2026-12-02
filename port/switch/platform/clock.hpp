// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <chrono>
#include <cstdint>
#include <thread>

#if defined(__SWITCH__)
#include <switch.h>
#endif

namespace srhd_awa::platform::clock {
inline std::uint64_t Counter() noexcept {
#if defined(__SWITCH__)
  return armGetSystemTick();
#else
  return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}

inline std::uint64_t Frequency() noexcept {
#if defined(__SWITCH__)
  return armGetSystemTickFreq();
#else
  return 1000000000ULL;
#endif
}

inline std::uint64_t CounterToNanoseconds(std::uint64_t counter) noexcept {
#if defined(__SWITCH__)
  return armTicksToNs(counter);
#else
  return counter;
#endif
}

inline std::uint64_t NanosecondsToCounter(std::uint64_t ns) noexcept {
#if defined(__SWITCH__)
  return armNsToTicks(ns);
#else
  return ns;
#endif
}

inline std::uint64_t CounterToMicroseconds(std::uint64_t ticks) noexcept {
  return CounterToNanoseconds(ticks) / 1000ULL;
}

inline std::uint64_t Nanoseconds() noexcept { return CounterToNanoseconds(Counter()); }
inline std::uint64_t Microseconds() noexcept { return CounterToMicroseconds(Counter()); }
inline std::uint64_t Milliseconds64() noexcept { return Nanoseconds() / 1000000ULL; }
inline std::uint32_t Milliseconds() noexcept { return static_cast<std::uint32_t>(Milliseconds64()); }

inline void SleepMilliseconds(std::uint32_t milliseconds) {
#if defined(__SWITCH__)
  svcSleepThread(static_cast<std::int64_t>(milliseconds) * 1000000LL);
#else
  if (milliseconds == 0) std::this_thread::yield();
  else std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
#endif
}
}  // namespace srhd_awa::platform::clock
