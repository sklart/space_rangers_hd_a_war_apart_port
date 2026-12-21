// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "clock.hpp"
#include "diagnostics.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

namespace srhd_awa::platform::rangers_frame_work {

enum class Phase { Draw, Simulation, Input, ArcadeState, ArcadeAdvance, ArcadeCamera, ArcadeWorldGeometry, ArcadeVisuals, ArcadeRepulsion, Count };
inline constexpr std::array names{"draw", "simulation", "input", "arcade_state", "arcade_advance", "arcade_camera", "arcade_world_geometry", "arcade_visuals", "arcade_repulsion"};
static_assert(names.size() == static_cast<unsigned>(Phase::Count));

struct Row {
    std::uint64_t started{}, calls{}, sum{}, maximum{};
    bool active{};
};

inline thread_local std::array<std::array<Row,names.size()>,2> counters{};

using PointerTimes = std::array<std::uint64_t,2>;
struct PendingPointer {
    int screen{-1};
    PointerTimes times{};
};
inline thread_local PendingPointer pending_pointer;

inline void PointerDispatched(int screen, bool touch) noexcept {
    if (pending_pointer.screen != screen) pending_pointer = {screen};
    pending_pointer.times[touch] = clock::Microseconds();
}

inline PointerTimes TakePointerDispatches(int screen) noexcept {
    const auto pending = std::exchange(pending_pointer, {});
    return pending.screen == screen ? pending.times : PointerTimes{};
}

class Scope {
public:
    Scope(Phase phase, int screen, bool arcade, bool system_map) noexcept
        : phase_(phase), screen_(screen) {
        if (!arcade && !system_map) return;
        auto& row = counters[arcade ? 0 : 1][static_cast<unsigned>(phase)];
        if (row.active) return;
        row_ = &row;
        row.active = true;
        began_ = clock::Microseconds();
        if (row.calls == 0) row.started = began_;
    }

    ~Scope() {
        if (!row_) return;
        auto& row = *row_;
        const auto now = clock::Microseconds();
        const auto elapsed = now - began_;
        row.active = false;
        ++row.calls;
        row.sum += elapsed;
        row.maximum = std::max(row.maximum, elapsed);
        if (now - row.started < 5'000'000) return;
        diagnostics::Eventf(diagnostics::Category::Performance,diagnostics::Level::Info,
            "rangers_frame_work",
            "screen=%d phase=%s window_us=%llu calls=%llu total_us=%llu max_us=%llu",
            screen_,names[static_cast<unsigned>(phase_)],
            static_cast<unsigned long long>(now-row.started),
            static_cast<unsigned long long>(row.calls),
            static_cast<unsigned long long>(row.sum),
            static_cast<unsigned long long>(row.maximum));
        row = {};
    }

    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    Phase phase_;
    int screen_;
    std::uint64_t began_{};
    Row* row_{};
};

} // namespace srhd_awa::platform::rangers_frame_work
