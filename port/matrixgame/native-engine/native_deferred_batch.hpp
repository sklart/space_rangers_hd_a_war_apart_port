// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace srhd_awa::matrixgame::platform3g {
// One submitted batch alongside the recording batch. Moving ownership before
// submission keeps both sets of backing resources live on a queue error.
template<class Storage> class NativeDeferredBatch {
    static_assert(std::is_nothrow_swappable_v<Storage>);
    Storage spare_{};
    bool pending_{};
public:
    bool Pending() const noexcept { return pending_; }
    template<class Prepare> bool PrepareSpare(Prepare prepare) {
        return !pending_ && prepare(spare_);
    }
    template<class Submit> void SubmitBatch(Storage& recording, Submit submit) {
        if (pending_) throw std::logic_error("native deferred slot still in use");
        std::swap(recording, spare_);
        pending_ = true;
        submit();
    }
    template<class Recycle> void RetireCompleted(Recycle recycle) noexcept {
        static_assert(noexcept(recycle(spare_)));
        if (pending_) {
            recycle(spare_);
            pending_ = false;
        }
    }
};
}
