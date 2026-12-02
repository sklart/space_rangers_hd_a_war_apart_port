// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "touch_input.hpp"

namespace srhd_awa::platform {

// Delay a map tap until release, so a swipe never orders a ship.
struct MapSwipe {
  const void* owner{};
  int x{}, y{}, center_x{}, center_y{};
  std::uint32_t keys{};
  bool dragging{};
  void Cancel() { *this = {}; }
  void Begin(const void* screen, int px, int py, int cx, int cy, std::uint32_t state) {
    *this = {screen, px, py, cx, cy, state, false};
  }
  bool Move(const void* screen, int px, int py) {
    if (owner != screen) return false;
    return touch_input::UpdateDrag(dragging, x, y, px, py) != touch_input::DragUpdate::Pending;
  }
};

}  // namespace srhd_awa::platform
