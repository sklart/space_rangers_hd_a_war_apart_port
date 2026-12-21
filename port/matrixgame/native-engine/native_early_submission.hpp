// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>

namespace srhd_awa::matrixgame::platform3g {
class NativeEarlySubmission {
    std::uint64_t previous_draws_{};
    bool attempted_{};
    unsigned high_wait_frames_{};
public:
    void Presented(std::uint64_t draws,std::uint64_t gpu_wait_us=0)noexcept{
        previous_draws_=draws;
        if(draws<640 || gpu_wait_us<8000)high_wait_frames_=0;
        else if(gpu_wait_us>=12000 && high_wait_frames_<3)++high_wait_frames_;
    }
    bool EarlierOnGpuWait()const noexcept{return high_wait_frames_>=3;}
    void BeginFrame()noexcept{attempted_=false;}
    void Attempt()noexcept{attempted_=true;}
    void Reset()noexcept{previous_draws_=0;high_wait_frames_=0;BeginFrame();}
    bool Ready(std::uint64_t first_batch_draws)const noexcept{
        // Use draw count because resident geometry makes upload bytes a poor
        // predictor of the amount of work already queued.
        if(previous_draws_<640)return false;
        return first_batch_draws>=std::clamp(previous_draws_/3,std::uint64_t(256),std::uint64_t(512));
    }
    bool Opportunistic(std::uint64_t batch_draws,std::uint64_t visible_draws,bool pending)const noexcept{
        if(attempted_ || pending)return false;
        // Use actual work in the visible frame. An earlier offscreen drain
        // must not prevent overlap, and a sudden spike can trigger on its own.
        if(previous_draws_<640)return batch_draws>=256 && visible_draws>=768;
        // A sustained long completion wait is a signal to overlap more of the
        // first list with CPU recording. Still submit at most once early.
        const auto threshold=EarlierOnGpuWait()?std::clamp(previous_draws_/5,std::uint64_t(160),std::uint64_t(256)):
            std::clamp(previous_draws_/3,std::uint64_t(256),std::uint64_t(384));
        return batch_draws>=threshold && visible_draws>=threshold;
    }
};
}
