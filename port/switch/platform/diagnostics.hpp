// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <cstdio>
#include <string_view>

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

inline constexpr std::size_t MaxDetailBytes = 383;

inline void WriteEvent(std::FILE* sink, Category category, Level level, const char* event,
                       std::string_view detail = {}) noexcept {
    if (detail.empty()) {
        std::fprintf(sink, "[%s] level=%s event=%s\n", Name(category), Name(level), event);
        return;
    }
    std::array<char, MaxDetailBytes + 1> line{};
    detail = detail.substr(0, MaxDetailBytes);
    for (std::size_t i = 0; i < detail.size(); ++i) {
        const auto byte = static_cast<unsigned char>(detail[i]);
        line[i] = byte < 32 || byte == 127 ? '?' : detail[i];
    }
    std::fprintf(sink, "[%s] level=%s event=%s %s\n", Name(category), Name(level), event, line.data());
}

inline void Event(Category category, Level level, const char* event, std::string_view detail = {}) noexcept {
    WriteEvent(stderr, category, level, event, detail);
}

template<class... Args>
inline void Eventf(Category category, Level level, const char* event, const char* fields, Args... args) noexcept {
    std::array<char, MaxDetailBytes + 1> detail{};
    const auto length = std::snprintf(detail.data(), detail.size(), fields, args...);
    if (length <= 0) Event(category, level, event);
    else Event(category, level, event, {detail.data(), static_cast<std::size_t>(length) < MaxDetailBytes ?
        static_cast<std::size_t>(length) : MaxDetailBytes});
}

}  // namespace srhd_awa::platform::diagnostics
