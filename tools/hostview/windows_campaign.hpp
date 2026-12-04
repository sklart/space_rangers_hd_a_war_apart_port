// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <filesystem>

namespace srhd_awa::hostview {
void RunWindowsCampaign(const std::filesystem::path& resources,
                        const std::filesystem::path& user);
bool InstallWindowsMatrixGame();
}
