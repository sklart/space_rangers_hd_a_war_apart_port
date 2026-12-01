// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <switch.h>

namespace srhd_awa::platform::switch_hid {

struct PadSample {
    std::uint64_t buttons;
    HidAnalogStickState left;
    HidAnalogStickState right;
};

inline PadSample SamplePad(PadState& pad) {
    padUpdate(&pad);
    return {padGetButtons(&pad), padGetStickPos(&pad, 0), padGetStickPos(&pad, 1)};
}

inline std::size_t ReadTouch(HidTouchScreenState* samples, std::size_t count) {
    static const bool initialized = [] {
        hidInitializeTouchScreen();
        return true;
    }();
    (void)initialized;
    return hidGetTouchScreenStates(samples, count);
}

}  // namespace srhd_awa::platform::switch_hid
