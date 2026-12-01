// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "native_optimization_mask.hpp"
#include "storage_paths.hpp"

#include <optional>

namespace srhd_awa::app {

void RunOriginalGame(const StoragePaths& paths,
                     std::optional<matrixgame::platform3g::OptimizationBits> battle_options);

}  // namespace srhd_awa::app
