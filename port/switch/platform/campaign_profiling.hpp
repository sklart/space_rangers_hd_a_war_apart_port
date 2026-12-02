#pragma once

namespace srhd_awa::platform::campaign_profiling {
#if defined(SRHD_CAMPAIGN_PROFILING)
inline constexpr bool Enabled = SRHD_CAMPAIGN_PROFILING != 0;
#else
inline constexpr bool Enabled = true;
#endif
}

#include "clock.hpp"
#include "galaxy_generation_state.hpp"
#include <array>
#include <atomic>
#include <cstdio>

#if !defined(SRHD_CAMPAIGN_PROFILING) || SRHD_CAMPAIGN_PROFILING
#include "units/GlobalsV.hpp"
#if defined(SRHD_RANGERS_DISABLE_LEGACY_PROFILING)
#include "diagnostics.hpp"
#else
#include "failure_diagnostics.hpp"
#endif

namespace srhd_awa::platform::campaign_profiling {
inline void Write([[maybe_unused]] const char* event, const char* detail) noexcept {
#if defined(SRHD_RANGERS_DISABLE_LEGACY_PROFILING)
  diagnostics::Event(diagnostics::Category::Performance, diagnostics::Level::Debug, event, detail);
#else
  // Host scenarios read the original turn markers from their control log.
  failure_diagnostics::Write(detail);
#endif
}
}
#endif

namespace srhd_awa::platform::e2e58_generation_profile {
#if defined(__SWITCH__) || !defined(SRHD_CAMPAIGN_PROFILING) || SRHD_CAMPAIGN_PROFILING
struct Counters {
  std::atomic<std::uint64_t> calls{}, samples{}, microseconds{};
};
inline std::array<Counters, 6> counters;
inline constexpr const char* names[] = {"star-day", "star-prepare", "ship-day",
                                       "ship-logic", "equipment", "bonus"};
inline void Reset() noexcept {
  for (auto& counter : counters) {
    counter.calls.store(0, std::memory_order_relaxed);
    counter.samples.store(0, std::memory_order_relaxed);
    counter.microseconds.store(0, std::memory_order_relaxed);
  }
}
class Scope {
  unsigned id_;
  bool sampled_{};
  std::uint64_t began_{};
public:
  explicit Scope(unsigned id) : id_(id) {
    if (galaxy_generation_state::Stage() != 6) return;
    sampled_ = (counters[id].calls.fetch_add(1, std::memory_order_relaxed) & 63u) == 0;
    if (sampled_) began_ = clock::Microseconds();
  }
  ~Scope() noexcept {
    if (!sampled_) return;
    counters[id_].microseconds.fetch_add(clock::Microseconds() - began_, std::memory_order_relaxed);
    counters[id_].samples.fetch_add(1, std::memory_order_relaxed);
  }
};
inline void Flush() noexcept {
  // Cumulative atomics avoid cross-thread window reset races. Inclusive times
  // are sampled every 64 calls; they must not be summed or treated as totals.
  for (unsigned i = 0; i < counters.size(); ++i) {
    auto& c = counters[i];
    char line[192]{};
    std::snprintf(line, sizeof(line),
        "generation function=%s calls=%llu sampled=%llu sampled_inclusive_us=%llu stride=64",
        names[i], static_cast<unsigned long long>(c.calls.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(c.samples.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(c.microseconds.load(std::memory_order_relaxed)));
    galaxy_generation_state::Log(diagnostics::Level::Info, line);
  }
}
#else
class Scope {
public:
  explicit constexpr Scope(unsigned) noexcept {}
};
inline constexpr void Flush() noexcept {}
inline constexpr void Reset() noexcept {}
#endif
}

namespace srhd_awa::platform {
// Keep the counters shared when archived gameplay objects are linked together.
namespace generation_profiler = e2e58_generation_profile;

class TurnProfile {
#if !defined(SRHD_CAMPAIGN_PROFILING) || SRHD_CAMPAIGN_PROFILING
  const char* operation_;
  std::uint64_t began_;
  int screen_;
public:
  explicit TurnProfile(const char* operation) : operation_(operation),
      began_(clock::Microseconds()), screen_(GlobalsV::CurrentScreenId) {}
  ~TurnProfile() noexcept {
    if (screen_ == 3) return; // Intro generation has its own sampled profiler.
    char line[160]{};
    std::snprintf(line, sizeof(line), "turn operation=%s screen=%d elapsed_us=%llu",
        operation_, screen_, static_cast<unsigned long long>(clock::Microseconds() - began_));
    campaign_profiling::Write("turn_timing", line);
  }
#else
public:
  explicit constexpr TurnProfile(const char*) noexcept {}
#endif
};

class GalaxyTurnWindow {
#if !defined(SRHD_CAMPAIGN_PROFILING) || SRHD_CAMPAIGN_PROFILING
  std::uint64_t began_ = clock::Microseconds();
  std::uint64_t stars_{};
public:
  void BeginStars() noexcept { stars_ = clock::Microseconds(); }
  void EndStars() noexcept { stars_ = clock::Microseconds() - stars_; }

  void Finish(int star_count) {
    static std::uint64_t star_sum_us = 0;
    static std::uint64_t turn_sum_us = 0;
    static unsigned turns = 0;
    star_sum_us += stars_;
    turn_sum_us += clock::Microseconds() - began_;
    if (++turns != 25) return;
    char detail[160]{};
    std::snprintf(detail, sizeof(detail), "galaxy turn segment=25 star_us=%llu total_us=%llu stars=%d",
        static_cast<unsigned long long>(star_sum_us),
        static_cast<unsigned long long>(turn_sum_us), star_count);
#if defined(SRHD_RANGERS_DISABLE_LEGACY_PROFILING)
    campaign_profiling::Write("galaxy_turn_window", detail);
#else
    stage_log::Log(detail);
#endif
    star_sum_us = 0;
    turn_sum_us = 0;
    turns = 0;
  }
#else
public:
  constexpr void BeginStars() const noexcept {}
  constexpr void EndStars() const noexcept {}
  constexpr void Finish(int) const noexcept {}
#endif
};
}
