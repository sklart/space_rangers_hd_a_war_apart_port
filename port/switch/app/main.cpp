// SPDX-License-Identifier: GPL-2.0-or-later
#include "diagnostics.hpp"
#include "ec_file_adapter.hpp"
#include "original_game.hpp"
#include "product_version.hpp"
#include "storage_paths.hpp"
#include "switch_services.hpp"
#include "user_root.hpp"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <stdexcept>

extern "C" __attribute__((visibility("hidden"))) const unsigned char __srhd_build_id[];

#define SRHD_UTF16_LITERAL(value) SRHD_UTF16_LITERAL_IMPL(value)
#define SRHD_UTF16_LITERAL_IMPL(value) u##value

namespace {
namespace renderer = srhd_awa::matrixgame::platform3g;
namespace platform = srhd_awa::platform;
namespace diagnostics = platform::diagnostics;
#ifdef SRHD_TEST_STORAGE
constexpr auto data_profile = srhd_awa::app::DataProfile::Testing;
#else
constexpr auto data_profile = srhd_awa::app::DataProfile::Production;
#endif

renderer::RendererProfile ReadRendererProfile([[maybe_unused]] const std::filesystem::path& user) {
#ifdef SRHD_RENDERER_BENCHMARK
    const auto path = user / "gpu-baseline.txt";
    if (auto* file = std::fopen(path.c_str(), "r")) {
        char setting[32]{};
        const auto profile = std::fgets(setting, sizeof(setting), file)
            ? renderer::ParseBenchmarkProfile(setting) : renderer::RendererProfile::Release;
        std::fclose(file);
        return profile;
    }
#endif
    return renderer::RendererProfile::Release;
}

void LogApplication(const std::filesystem::path& logs, renderer::RendererProfile renderer_profile) {
    // The GNU SHA-1 build-id note ends in a 20-byte descriptor following the
    // twelve-byte ELF note header and the four bytes of the name "GNU".
    constexpr char digits[] = "0123456789abcdef";
    char build_id[41]{};
    for (unsigned i = 0; i < 20; ++i) {
        const auto value = __srhd_build_id[16 + i];
        build_id[2 * i] = digits[value >> 4];
        build_id[2 * i + 1] = digits[value & 15];
    }
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto epoch = std::chrono::duration_cast<std::chrono::microseconds>(now).count();
    std::fprintf(stderr,
                 "[%s] level=%s version=%s git=%s dirty=%d build_id=%s run_id=%lld-%llu "
                 "profile=%s renderer_profile=%s logs=%s\n",
                 diagnostics::Name(diagnostics::Category::Application), diagnostics::Name(diagnostics::Level::Info),
                 MATRIXGAME_PRODUCT_VERSION, MATRIXGAME_PRODUCT_GIT_SHA, MATRIXGAME_PRODUCT_DIRTY,
                 build_id, static_cast<long long>(epoch), static_cast<unsigned long long>(armGetSystemTick()),
                 MATRIXGAME_PRODUCT_PROFILE, renderer::RendererProfileName(renderer_profile), logs.c_str());
}
}

int main() {
    try {
        const auto paths = srhd_awa::app::ProductStorage(data_profile);
        platform::user_root::SetRoot(paths.user.generic_string(), platform::user_root::Layout::Product);
        platform::ec_file::SetGameRoot(paths.game.generic_string());
        if (!platform::user_root::EnsureLayout())
            throw std::runtime_error("user data layout unavailable");
        const auto logs = paths.Logs();
        if (!std::freopen((logs / "stdout.log").c_str(), "a", stdout) ||
            !std::freopen((logs / "stderr.log").c_str(), "a", stderr))
            throw std::runtime_error("user log files unavailable");
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        std::setvbuf(stderr, nullptr, _IONBF, 0);
        const auto profile = ReadRendererProfile(paths.user);
        const auto optimization = renderer::BattleOptions(profile);
        LogApplication(logs, profile);
        diagnostics::Event(diagnostics::Category::Filesystem, diagnostics::Level::Info, "user_layout_ready");
        if (!platform::user_root::NormalizeProductLayout())
            diagnostics::Event(diagnostics::Category::Filesystem, diagnostics::Level::Warning, "legacy_layout_retained_entries");
        srhd_awa::app::InitializeSwitchServices();
        diagnostics::Event(diagnostics::Category::Platform, diagnostics::Level::Info, "switch_services_ready");
        std::filesystem::current_path(paths.game);
        platform::product_version = SRHD_UTF16_LITERAL(MATRIXGAME_PRODUCT_VERSION);
        std::fprintf(stderr, "[MATRIX_OPT] requested_battle_mask=%llu\n",
                     static_cast<unsigned long long>(optimization));
        srhd_awa::app::RunOriginalGame(paths, optimization);
        return 0;
    } catch (const std::exception& error) {
        diagnostics::Eventf(diagnostics::Category::Application, diagnostics::Level::Error,
                            "application_failed", "reason=%s", error.what());
    } catch (...) {
        diagnostics::Event(diagnostics::Category::Application, diagnostics::Level::Error, "application_failed_unknown");
    }
    return 1;
}
