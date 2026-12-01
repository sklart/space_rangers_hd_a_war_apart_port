// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform_switch.hpp"

#include <stdexcept>
#include <switch.h>

namespace srhd_awa::app {

inline void InitializeSwitchServices() {
    namespace platform = matrixgame::platform3g;
    const auto type = appletGetAppletType();
    if (type != AppletType_Application && type != AppletType_SystemApplication)
        throw std::runtime_error("application mode required");
    if (!serviceIsActive(hidGetServiceSession()) || !hidGetSharedmemAddr())
        throw std::runtime_error("libnx HID service required");
    hidInitializeNpad();
    const HidNpadIdType controllers[]{HidNpadIdType_No1, HidNpadIdType_Handheld};
    platform::CheckDeviceResult(static_cast<platform::DeviceResult>(hidSetSupportedNpadIdType(controllers, 2)),
                                "Npad player IDs");
    platform::CheckDeviceResult(static_cast<platform::DeviceResult>(hidSetSupportedNpadStyleSet(HidNpadStyleSet_NpadFullCtrl)),
                                "Npad styles");
    platform::CheckDeviceResult(static_cast<platform::DeviceResult>(appletSetAppletWindowVisibility(true)),
                                "applet visibility");
}

// Keep the window and display alive until every user of the device is gone.
struct SwitchPresentation {
    matrixgame::platform3g::SwitchDisplay display;
    matrixgame::platform3g::SwitchWindow window{display.NativeWindow(), true, &display};
    matrixgame::platform3g::DekoDevice device{window};
};

}  // namespace srhd_awa::app
