// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstdio>

namespace srhd_awa::platform::diagnostics {

enum class Category { Application, Platform, Input, Audio, Filesystem, Save, Rangers, MatrixGame, Renderer, Performance };
enum class Level { Trace, Debug, Info, Warning, Error };

constexpr const char* Name(Category category) noexcept {
    switch (category) {
    case Category::Application: return "APPLICATION";
    case Category::Platform: return "PLATFORM";
    case Category::Input: return "INPUT";
    case Category::Audio: return "AUDIO";
    case Category::Filesystem: return "FILESYSTEM";
    case Category::Save: return "SAVE";
    case Category::Rangers: return "RANGERS";
    case Category::MatrixGame: return "MATRIXGAME";
    case Category::Renderer: return "RENDERER";
    case Category::Performance: return "PERFORMANCE";
    }
    return "UNKNOWN";
}

constexpr const char* Name(Level level) noexcept {
    switch (level) {
    case Level::Trace: return "Trace";
    case Level::Debug: return "Debug";
    case Level::Info: return "Info";
    case Level::Warning: return "Warning";
    case Level::Error: return "Error";
    }
    return "Unknown";
}

inline void Event(Category category, Level level, const char* event) noexcept {
    std::fprintf(stderr, "[%s] level=%s event=%s\n", Name(category), Name(level), event);
}

}  // namespace srhd_awa::platform::diagnostics
