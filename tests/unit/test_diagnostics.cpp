// SPDX-License-Identifier: GPL-2.0-or-later
#include "diagnostics.hpp"

#include <cassert>
#include <cstdio>
#include <string>

namespace diag = srhd_awa::platform::diagnostics;

int main() {
    auto* sink = std::tmpfile();
    assert(sink);
    diag::WriteEvent(sink, diag::Category::MatrixGame, diag::Level::Info, "battle_loop_started");
    const std::string_view reason{"reason=line\nbreak\r\0end", 22};
    diag::WriteEvent(sink, diag::Category::Audio, diag::Level::Error, "audio_device_failed", reason);
    diag::WriteEvent(sink, diag::Category::Input, diag::Level::Info, "controller_changed",
                     std::string(diag::MaxDetailBytes + 100, 'x'));
    std::rewind(sink);
    char line[512];
    assert(std::fgets(line, sizeof(line), sink));
    assert(std::string_view(line) == "[MATRIXGAME] level=Info event=battle_loop_started\n");
    assert(std::fgets(line, sizeof(line), sink));
    assert(std::string_view(line) == "[AUDIO] level=Error event=audio_device_failed reason=line?break??end\n");
    assert(std::fgets(line, sizeof(line), sink));
    constexpr std::string_view prefix = "[INPUT] level=Info event=controller_changed ";
    const std::string_view rendered = line;
    assert(rendered.starts_with(prefix) && rendered.ends_with('\n'));
    assert(rendered.size() == prefix.size() + diag::MaxDetailBytes + 1);
    assert(std::fgets(line, sizeof(line), sink) == nullptr);
    std::fclose(sink);
}
