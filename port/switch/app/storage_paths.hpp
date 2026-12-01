// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <filesystem>

namespace srhd_awa::app {

inline constexpr auto SwitchRoot = "sdmc:/switch/space-rangers-hd-a-war-apart";

enum class DataProfile { Production, Testing };

struct StoragePaths {
    std::filesystem::path game;
    std::filesystem::path user;

    std::filesystem::path Logs() const { return user / "logs"; }
    std::filesystem::path BattleRuntime() const { return user / "runtime" / "matrixgame"; }
};

inline StoragePaths ProductStorage(DataProfile profile) {
    const std::filesystem::path root(SwitchRoot);
    return {root / "game", profile == DataProfile::Testing ? root / "profiles" / "testing" : root};
}

}  // namespace srhd_awa::app
