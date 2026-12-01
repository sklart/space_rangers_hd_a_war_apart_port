// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstdint>

#if defined(SRHD_RANGERS_DISABLE_LEGACY_PROFILING)
namespace srhd_awa::platform::performance_diagnostics {
inline constexpr int Mode() noexcept { return 0; }
inline constexpr bool SceneEnabled() noexcept { return false; }
inline constexpr void AsyncLog(const char*, const char*) noexcept {}
inline constexpr void Record(const char*, std::uint64_t = 0, std::int64_t = -1,
                             std::int64_t = 0, std::int64_t = 0) noexcept {}
inline constexpr void TickBatch(std::uint64_t, std::uint32_t) noexcept {}

struct Scope {
    explicit constexpr Scope(const char*, bool = false) noexcept {}
};
}  // namespace srhd_awa::platform::performance_diagnostics
#else
#include "e2e515_perf.hpp"
namespace srhd_awa::platform {
namespace performance_diagnostics = perf515;
}
#endif
