// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "controller_connection.hpp"
#include <cstddef>
#include <cstdint>
#include <switch.h>

namespace srhd_awa::platform::switch_hid {

struct PadSample {
    std::uint64_t buttons;
    HidAnalogStickState left;
    HidAnalogStickState right;
    ControllerSource source;
};

inline PadSample SamplePad(PadState& pad) {
    padUpdate(&pad);
    const auto styles = padGetStyleSet(&pad);
    const bool handheld = padIsHandheld(&pad);
    const bool player_one = padIsNpadActive(&pad, HidNpadIdType_No1);
    const bool full_key = styles & HidNpadStyleTag_NpadFullKey;
    const bool joy_dual = styles & HidNpadStyleTag_NpadJoyDual;
    const bool joy_left = styles & HidNpadStyleTag_NpadJoyLeft;
    const bool joy_right = styles & HidNpadStyleTag_NpadJoyRight;
    const auto style = handheld ? ControllerStyle::Handheld :
        full_key ? ControllerStyle::FullKey : joy_dual ? ControllerStyle::JoyDual : ControllerStyle::Unsupported;
    const auto identity = static_cast<std::uint8_t>(handheld | (player_one << 1) |
        (full_key << 2) | (joy_dual << 3) | (joy_left << 4) | (joy_right << 5));
    return {padGetButtons(&pad), padGetStickPos(&pad, 0), padGetStickPos(&pad, 1),
            {style, identity, padIsConnected(&pad)}};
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
