// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstdint>
#include <optional>

namespace srhd_awa::platform::touch_input {

inline constexpr int ScreenWidth = 1280;
inline constexpr int ScreenHeight = 720;
inline constexpr int DragThreshold = 12;

inline constexpr std::int64_t ScaleCoordinate(std::int64_t coordinate, std::int64_t extent,
                                              int source_extent) noexcept {
    return coordinate * extent / source_extent;
}

struct ScreenPoint {int x,y;};

inline constexpr std::optional<ScreenPoint> MapScreenPoint(std::uint32_t x,std::uint32_t y,
                                                            int width,int height) noexcept {
    if(width<=0 || height<=0 || x>=ScreenWidth || y>=ScreenHeight)return std::nullopt;
    return ScreenPoint{int(ScaleCoordinate(x,width,ScreenWidth)),
                       int(ScaleCoordinate(y,height,ScreenHeight))};
}

enum class DragUpdate { Pending, Started, Continuing };

// Once crossed, the threshold stays crossed until the owner ends or cancels
// the contact. Picking an origin and applying the movement belong to the mode.
inline constexpr DragUpdate UpdateDrag(bool& dragging, int origin_x, int origin_y,
                                       int x, int y) noexcept {
    if (dragging) return DragUpdate::Continuing;
    const auto dx = static_cast<std::int64_t>(x) - origin_x;
    const auto dy = static_cast<std::int64_t>(y) - origin_y;
    if (dx > -DragThreshold && dx < DragThreshold && dy > -DragThreshold && dy < DragThreshold)
        return DragUpdate::Pending;
    dragging = true;
    return DragUpdate::Started;
}

}  // namespace srhd_awa::platform::touch_input
