// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <string_view>

namespace srhd_awa::platform {
// The product entry sets this before calling the original game. Historical
// startup paths leave it empty and keep the original version label.
inline std::u16string_view product_version;
}
