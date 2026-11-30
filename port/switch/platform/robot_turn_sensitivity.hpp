// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <string_view>

namespace srhd_awa::platform::robot_turn {
inline constexpr int DefaultSensitivity=35;
inline constexpr int MinimumSensitivity=10;
inline int sensitivity=DefaultSensitivity;
inline thread_local float axis{};

inline int ParseSensitivity(std::u16string_view value) noexcept {
    if(value.empty() || value.size()>3)return DefaultSensitivity;
    int parsed{};
    for(const auto digit:value){
        if(digit<u'0' || digit>u'9')return DefaultSensitivity;
        parsed=parsed*10+(digit-u'0');
    }
    return std::clamp(parsed,MinimumSensitivity,100);
}
inline float TurnFraction(int stick,int percent) noexcept {
    constexpr int deadzone=12000, maximum=32767;
    stick=std::clamp(stick,-maximum,maximum);
    const int magnitude=std::max(stick,-stick);
    const float normalized=float(std::max(0,magnitude-deadzone))/float(maximum-deadzone);
    return (stick<0?-1.f:1.f)*normalized*normalized*float(std::clamp(percent,MinimumSensitivity,100))*.01f;
}
}
