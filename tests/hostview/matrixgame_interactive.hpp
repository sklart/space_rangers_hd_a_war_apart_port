// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace srhd_awa::hostview {
// The caller owns the window, renderer, resources and battle transition.
void play_battle(void* window, void (*enter)(void*), void* context);
}
