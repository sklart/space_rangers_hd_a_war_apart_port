// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "native_input_engine.hpp"
#include "../../switch/platform/controller_connection.hpp"
#include "../../switch/platform/held_input.hpp"
#include "native_cursor.hpp"
#include "native_battle_pad.hpp"
#include "native_touch_gesture.hpp"
#include <switch.h>
namespace srhd_awa::matrixgame::native_input {
class SwitchInput {
public:
    explicit SwitchInput(native_cursor::Store& store):router_(sink_),cursor_(store){}
    void Attach();void Detach()noexcept;
    void Focus(bool);
    void Resumed();
    void Poll(unsigned width,unsigned height,bool active);
    bool SampleRobotAimForDisplay(unsigned width,unsigned height,bool active,int& x,int& y);
    void ConstrainToExtent(unsigned width,unsigned height);
    void Warp(int,int,unsigned,unsigned);
    void CancelHeldInput();
private:
    EngineSink sink_;Router router_;native_cursor::Store& cursor_;
    PadState pad_{};std::bitset<256> saved_keys_;bool attached_{},restore_position_{};
    std::uint64_t keyboard_sample_{},mouse_sample_{},touch_sample_{},last_ms_{};
    std::uint64_t aim_late_ms_{};
    int aim_origin_x_{},aim_origin_y_{};
    platform::HeldUntilRelease<std::bitset<256>> blocked_keyboard_;
    platform::ControllerReconnectGate pad_input_;
    BattlePadContextGate pad_context_;
    platform::HeldUntilRelease<unsigned> blocked_mouse_,blocked_touch_;
    bool keyboard_known_{},mouse_known_{},touch_known_{};
    float pointer_x_{},pointer_y_{};std::uint32_t touch_id_{};bool touching_{};
    TouchGesture touch_gesture_;ZoomRepeat zoom_repeat_;bool battle_touch_{},touch_wait_release_{};int touch_x_{},touch_y_{};
    PinchZoom pinch_zoom_;std::uint32_t pinch_first_{},pinch_second_{};
    const wchar_t* touch_dialog_{};
    void Prime();
};
}
