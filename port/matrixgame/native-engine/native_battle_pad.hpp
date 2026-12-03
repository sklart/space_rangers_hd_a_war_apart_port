// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "MatrixConfig.hpp"
#include "MatrixMap.hpp"
#include "StringConstants.hpp"
#include "native_input.hpp"
#include "native_stick_policy.hpp"
#include "../../switch/platform/controller_connection.hpp"
#include <cwchar>

namespace srhd_awa::matrixgame::native_input {
enum class BattlePadContext { Battle, DirectRobot, CampaignUi, ConfirmDialog };

inline BattlePadContext ResolveBattlePadContext(bool campaign_ui, const CMatrixMap* map,
                                                bool direct_robot) noexcept {
    if (campaign_ui) return BattlePadContext::CampaignUi;
    if (map && map->m_DialogModeName &&
        (map->m_DialogModeHints.size() > 1 || std::wcscmp(map->m_DialogModeName, TEMPLATE_DIALOG_MENU) != 0))
        return BattlePadContext::ConfirmDialog;
    return direct_robot ? BattlePadContext::DirectRobot : BattlePadContext::Battle;
}

class BattlePadContextGate {
public:
    struct Input { std::uint64_t buttons; bool left_allowed, right_allowed; };

    Input Filter(BattlePadContext context, std::uint64_t buttons,
                 bool left_displaced, bool right_displaced) noexcept {
        const bool changed = context != context_;
        if (changed) held_.Block(buttons);
        context_ = context;
        return {held_.Filter(buttons), left_.Accept(left_displaced, changed), right_.Accept(right_displaced, changed)};
    }

    bool CanSampleRight(BattlePadContext context) const noexcept {
        return context == context_ && !right_.Blocked();
    }

    bool Rebase(BattlePadContext context, std::uint64_t buttons,
                bool left_displaced, bool right_displaced) noexcept {
        if (context == context_) return false;
        Filter(context, buttons, left_displaced, right_displaced);
        return true;
    }

    void BlockHeld(std::uint64_t buttons, bool left_displaced, bool right_displaced) noexcept {
        held_.Block(buttons);
        left_.Accept(left_displaced, true);
        right_.Accept(right_displaced, true);
    }

private:
    BattlePadContext context_{BattlePadContext::Battle};
    platform::HeldUntilRelease<std::uint64_t> held_;
    platform::StickUntilNeutral left_, right_;
};

struct BattlePadButtons {
    bool a{}, b{}, x{}, y{}, plus{}, minus{}, l{}, r{}, zl{}, zr{};
    bool left{}, right{}, up{}, down{};
};

inline Sample MapBattlePad(const BattlePadButtons& buttons, const BattleSticks& sticks,
                           BattlePadContext context, const CMatrixConfig& config) {
    Sample sample;
    const auto key = [&](bool held, unsigned code) {
        if (held && code) sample.keys.set(code);
    };
    key(buttons.plus, 27);
    if (context == BattlePadContext::ConfirmDialog) {
        key(buttons.a || buttons.x, 13);
        key(buttons.b, 27);
        return sample;
    }
    sample.buttons = (buttons.a ? 1u : 0u) | (buttons.b ? 2u : 0u);
    if (context == BattlePadContext::CampaignUi) {
        key(buttons.left, 37); key(buttons.right, 39);
        key(buttons.up, 38); key(buttons.down, 40);
        key(buttons.l, 33); key(buttons.r, 34);
        key(buttons.x, 13); key(buttons.y, 32);
        key(buttons.minus, 9); key(buttons.zl, 16); key(buttons.zr, 17);
    } else {
        const auto action = [&](bool held, EKeyAction value) {
            key(held, config.m_KeyActions[value]);
        };
        action(buttons.left || sticks.camera.left, KA_SCROLL_LEFT);
        action(buttons.right || sticks.camera.right, KA_SCROLL_RIGHT);
        action(buttons.up || sticks.camera.up, KA_SCROLL_UP);
        action(buttons.down || sticks.camera.down, KA_SCROLL_DOWN);
        action(buttons.zl, KA_SHIFT); action(buttons.zr, KA_FIRE);
        action(buttons.l, KA_ROTATE_LEFT); action(buttons.r, KA_ROTATE_RIGHT);
        action(buttons.x, KA_UNIT_ENTER); action(buttons.y, KA_ORDER_CANCEL);
        action(buttons.minus && context == BattlePadContext::Battle, KA_ORDER_ROBOT_SWITCH2);
        action(sticks.robot.up, KA_UNIT_FORWARD); action(sticks.robot.down, KA_UNIT_BACKWARD);
    }
    return sample;
}
}
