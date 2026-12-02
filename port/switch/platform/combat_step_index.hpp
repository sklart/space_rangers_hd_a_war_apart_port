// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace srhd_awa::platform {

// Events are stored by the original turn owner. Only their schedule is indexed.
// Callers continue to read the live event at dispatch, including invalidated
// ship, target and weapon references.
class CombatStepIndex {
public:
    static constexpr std::int32_t End = -1;

    template<class StepOf>
    CombatStepIndex(std::int32_t steps, std::int32_t events, StepOf step_of) {
        if (events <= 0 || steps <= 0) return;
        steps_ = steps;
        links_.assign(static_cast<std::size_t>(steps) + events, End);
        for (auto event = events; event > 0;) {
            --event;
            const auto step = step_of(event);
            if (step < 0 || step >= steps) continue;
            links_[static_cast<std::size_t>(steps_) + event] = links_[step];
            links_[step] = event;
        }
    }

    std::int32_t First(std::int32_t step) const noexcept {
        return step >= 0 && step < steps_ ? links_[step] : End;
    }
    std::int32_t Next(std::int32_t event) const noexcept {
        return links_[static_cast<std::size_t>(steps_) + event];
    }

private:
    std::int32_t steps_{};
    std::vector<std::int32_t> links_;
};

}  // namespace srhd_awa::platform
