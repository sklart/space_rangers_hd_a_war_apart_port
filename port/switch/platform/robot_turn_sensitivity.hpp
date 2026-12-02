// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "controller_profiles.hpp"
#include "stick_axis.hpp"

namespace srhd_awa::platform::robot_turn {
inline thread_local float axis{};
inline float TurnFraction(int stick,int percent) noexcept {
    constexpr int deadzone=12000;
    const float normalized=stick_axis::Deflection<float>(stick,deadzone);
    return (stick<0?-1.f:1.f)*normalized*normalized*float(controller_profiles::ClampRobotTurnSensitivity(percent))*.01f;
}
}
