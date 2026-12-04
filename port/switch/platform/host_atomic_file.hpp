// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <chrono>
#include <filesystem>
#if defined(_WIN32)
#include <thread>
#endif

namespace srhd_awa::platform::host_atomic_file {
inline bool Publish(const std::filesystem::path& temporary, const std::filesystem::path& destination,
                    [[maybe_unused]] std::chrono::milliseconds share_retry) {
#if defined(_WIN32)
    const auto deadline = std::chrono::steady_clock::now() + share_retry;
#endif
    for (;;) {
        std::error_code error;
        std::filesystem::rename(temporary, destination, error);
        if (!error) return true;
#if defined(_WIN32)
        // A poll can hold the previous publication without delete sharing.
        constexpr int sharing_violation = 32;
        if ((error == std::errc::permission_denied || error.value() == sharing_violation) &&
            std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }
#endif
        return false;
    }
}
}
