// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cmath>

namespace srhd_awa::platform::arcade {
// On the normal polar range the great-circle angle is at least the difference
// in polar angles. Use a deliberately smaller conversion factor than GamePi/180
// and retain a 0.01-degree margin for the original trigonometric rounding.
// Near the boundary or for noncanonical input the original calculation decides.
inline bool PolarBandsMayOverlap(double first,double second,double sphere_radius,double distance) noexcept {
    if(!(first>=0 && first<=180 && second>=0 && second<=180 && sphere_radius>0 &&
         std::isfinite(sphere_radius) && distance>=0 && std::isfinite(distance)))return true;
    const auto separation=std::fabs(first-second);
    if(separation<=0.01)return true;
    const auto lower_bound=(separation-0.01)*0.01745329*sphere_radius;
    return !(lower_bound>distance);
}
}
