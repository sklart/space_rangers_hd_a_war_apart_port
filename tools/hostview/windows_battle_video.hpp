// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "platform_3g.hpp"
#include <filesystem>
#include <memory>

namespace srhd_awa::hostview {
class WindowsBattleVideo {
public:
    static std::unique_ptr<WindowsBattleVideo> Create(void* sdl_window);
    ~WindowsBattleVideo();
    void* Module() const;
    matrixgame::platform3g::Window& Window();
    matrixgame::platform3g::Device& Device();
    void Show(bool visible);
    bool CaptureFrame(const std::filesystem::path& path) const;

private:
    struct State;
    explicit WindowsBattleVideo(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};
}
