// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "native_profile_clock.hpp"

#include <optional>

namespace srhd_awa::matrixgame {

class FrameReportWindow {
public:
    enum class Status { Started, Collecting, Complete };
    struct Sample {
        Status status;
        std::uint64_t milliseconds{};
        std::uint64_t frames{};
    };

    void Reset() noexcept {
        start_.reset();
        frames_ = 0;
    }

    Sample ObserveFrame(profile_clock::Timestamp now) noexcept {
        if (!start_) {
            start_ = now;
            return {Status::Started};
        }
        ++frames_;
        if (!profile_clock::HasElapsedMilliseconds(*start_, now, 5000)) return {Status::Collecting};
        const auto milliseconds = profile_clock::ElapsedMicroseconds(*start_, now) / 1000;
        const Sample completed{Status::Complete, milliseconds, frames_};
        start_ = now;
        frames_ = 0;
        return completed;
    }

private:
    std::optional<profile_clock::Timestamp> start_;
    std::uint64_t frames_{};
};

}  // namespace srhd_awa::matrixgame
