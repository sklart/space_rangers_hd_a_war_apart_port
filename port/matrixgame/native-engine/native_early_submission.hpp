// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>

namespace srhd_awa::matrixgame::platform3g {
class NativeEarlySubmission {
    std::uint64_t previous_draws_{};
public:
    void Presented(std::uint64_t draws)noexcept{previous_draws_=draws;}
    void Reset()noexcept{previous_draws_=0;}
    bool Ready(std::uint64_t first_batch_draws)const noexcept{
        // Use draw count because resident geometry makes upload bytes a poor
        // predictor of the amount of work already queued.
        if(previous_draws_<640)return false;
        return first_batch_draws>=std::clamp(previous_draws_/3,std::uint64_t(256),std::uint64_t(512));
    }
};
}
