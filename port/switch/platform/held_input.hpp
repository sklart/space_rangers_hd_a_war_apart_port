// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace srhd_awa::platform {

// Ignore buttons held when an input owner changes until they are released.
// Other newly pressed buttons pass immediately.
template<class Mask>
class HeldUntilRelease {
    Mask blocked_{};
public:
    void Prime(Mask held) noexcept { blocked_ = held; }
    void Block(Mask held) noexcept { blocked_ |= held; }
    Mask Allowed(Mask held) const noexcept { return Mask(held & ~blocked_); }
    Mask Filter(Mask held) noexcept {
        blocked_ &= held;
        return Allowed(held);
    }
};

}  // namespace srhd_awa::platform
