// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "held_input.hpp"
#include <cstdint>

namespace srhd_awa::platform {

enum class ControllerStyle : std::uint8_t { Host, Handheld, JoyDual, FullKey, Unsupported };

struct ControllerSource {
    ControllerStyle style{ControllerStyle::Host};
    std::uint8_t ports_and_styles{};
    bool connected{true};
    constexpr std::uint16_t Key() const noexcept {
        return (static_cast<std::uint16_t>(style) << 8) | ports_and_styles;
    }
    friend constexpr bool operator==(const ControllerSource&, const ControllerSource&) = default;
};

class StickUntilNeutral {
public:
    bool Accept(bool displaced, bool source_changed) noexcept {
        if (source_changed || !displaced) blocked_ = displaced;
        return !blocked_;
    }
    bool Blocked() const noexcept { return blocked_; }
private:
    bool blocked_{};
};

class ControllerReconnectGate {
public:
    struct Sample {
        std::uint64_t buttons;
        bool left_allowed, right_allowed, source_changed;
    };

    void Prime(ControllerSource source, std::uint64_t buttons,
               bool left_displaced, bool right_displaced) noexcept {
        const bool changed = Observe(source);
        buttons_.Prime(source.connected ? buttons : 0);
        left_.Accept(source.connected && left_displaced, changed);
        right_.Accept(source.connected && right_displaced, changed);
    }

    Sample Update(ControllerSource source, std::uint64_t buttons,
                  bool left_displaced, bool right_displaced) noexcept {
        const bool changed = Observe(source);
        if (!source.connected) buttons = 0;
        if (changed) buttons_.Prime(buttons);
        return {buttons_.Filter(buttons),
                left_.Accept(source.connected && left_displaced, changed) && source.connected,
                right_.Accept(source.connected && right_displaced, changed) && source.connected,
                changed};
    }

    bool CanSampleRight(ControllerSource source) const noexcept {
        return known_ && source.connected && source == source_ && !right_.Blocked();
    }
private:
    bool Observe(ControllerSource source) noexcept {
        const bool changed = known_ && source != source_;
        source_ = source;
        known_ = true;
        return changed;
    }
    ControllerSource source_;
    bool known_{};
    HeldUntilRelease<std::uint64_t> buttons_;
    StickUntilNeutral left_, right_;
};

} // namespace srhd_awa::platform
