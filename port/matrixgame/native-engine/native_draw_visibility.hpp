// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace srhd_awa::matrixgame::platform3g {
// Each command list consumes a sealed arena. CPU writes precede submission and
// GPU draw commands never write into that arena. The first draw invalidates L2
// before consuming these ranges. GPU image dependencies have their own barriers.
class NativeDrawVisibility {
    bool issued_{};
public:
    bool InvalidateL2(bool once_per_list) noexcept {
        const bool current = !once_per_list || !issued_;
        issued_ = true;
        return current;
    }
    void Reset() noexcept { issued_ = false; }
};
}
