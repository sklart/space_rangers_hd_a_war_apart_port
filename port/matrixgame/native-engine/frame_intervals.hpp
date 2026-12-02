// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace srhd_awa::matrixgame {

class FrameIntervals {
public:
    struct Summary {
        std::uint64_t count{}, maximum_us{}, over_33ms{}, over_50ms{}, over_100ms{};
        std::uint64_t p50_us{}, p95_us{}, p99_us{};
        bool percentiles_valid{};
    };

    void Add(std::uint64_t duration_us) noexcept {
        if (summary_.count < samples_.size()) samples_[summary_.count] = duration_us;
        ++summary_.count;
        summary_.maximum_us = std::max(summary_.maximum_us, duration_us);
        summary_.over_33ms += duration_us > 33'333;
        summary_.over_50ms += duration_us > 50'000;
        summary_.over_100ms += duration_us > 100'000;
    }

    Summary Read() noexcept {
        auto result = summary_;
        if (result.count == 0 || result.count > samples_.size()) return result;
        const auto count = static_cast<std::size_t>(result.count);
        std::sort(samples_.begin(), samples_.begin() + count);
        const auto nearest_rank = [&](std::size_t percentile) {
            return samples_[(percentile * count + 99) / 100 - 1];
        };
        result.p50_us = nearest_rank(50);
        result.p95_us = nearest_rank(95);
        result.p99_us = nearest_rank(99);
        result.percentiles_valid = true;
        return result;
    }

    void Reset() noexcept { summary_ = {}; }

private:
    // Five-second windows cover at least 200 interval samples per second.
    // Overrun retains exact maxima and counts while withholding percentiles.
    std::array<std::uint64_t, 1024> samples_{};
    Summary summary_{};
};

}  // namespace srhd_awa::matrixgame
