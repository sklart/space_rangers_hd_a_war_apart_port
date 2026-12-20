// SPDX-License-Identifier: GPL-2.0-or-later
#include "native_input_switch.hpp"
#include "diagnostics.hpp"
#include "native_ui_target.hpp"
#include "native_stick_policy.hpp"
#include "native_camera_motion.hpp"
#include "../../switch/platform/clock.hpp"
#include "../../switch/platform/hid_history.hpp"
#include "../../switch/platform/robot_turn_sensitivity.hpp"
#include "../../switch/platform/switch_hid.hpp"
#include "../../switch/platform/touch_input.hpp"
#include "platform_3g.hpp"
#include "MatrixConfig.hpp"
#include "MatrixMap.hpp"
#include "MatrixSide.hpp"
#include <algorithm>
#include <cmath>
namespace srhd_awa::matrixgame::native_input {
namespace robot_turn=srhd_awa::platform::robot_turn;
namespace switch_hid=srhd_awa::platform::switch_hid;
namespace hid_history=srhd_awa::platform::hid_history;
namespace touch_input=srhd_awa::platform::touch_input;
namespace {
using platform::clock::Milliseconds64;
bool DirectRobot(){
    return !CurrentUiTarget() && g_MatrixMap && g_MatrixMap->GetPlayerSide() &&
        g_MatrixMap->GetPlayerSide()->IsRobotMode();
}
Sample Keyboard(const HidKeyboardState& value){Sample sample;
    for(unsigned key=0;key<256;++key)if(hidKeyboardStateGetKey(&value,HidKeyboardKey(key))){const auto vk=HidKeyToVirtual(key);if(vk)sample.keys.set(vk);}
    if(value.modifiers&HidKeyboardModifier_Control)sample.keys.set(17);
    if(value.modifiers&HidKeyboardModifier_Shift)sample.keys.set(16);
    if(value.modifiers&(HidKeyboardModifier_LeftAlt|HidKeyboardModifier_RightAlt))sample.keys.set(18);
    return sample;
}
}
void SwitchInput::Attach(){
    if(attached_)throw std::logic_error("native input already attached");
    if(!serviceIsActive(hidGetServiceSession()) || !hidGetSharedmemAddr())throw platform3g::Unsupported("live libnx HID service/shared memory required");
    saved_keys_=ReadEngineKeys();
    // Idempotent libnx peripheral activation; no service shutdown or Npad policy change.
    hidInitializeMouse();hidInitializeKeyboard();padInitializeDefault(&pad_);
    pad_input_={};pad_context_={};
    router_.Reset();keyboard_known_=mouse_known_=touch_known_=touching_=false;touch_gesture_.Cancel();pinch_zoom_.Cancel();zoom_repeat_.Reset();
    last_ms_=Milliseconds64();pointer_x_=float(cursor_.Read().x);pointer_y_=float(cursor_.Read().y);restore_position_=true;attached_=true;
}
void SwitchInput::Detach()noexcept{if(attached_){router_.Reset();touch_gesture_.Cancel();pinch_zoom_.Cancel();zoom_repeat_.Reset();camera_motion::Reset();robot_turn::axis=0;RestoreEngineKeys(saved_keys_);attached_=false;}}
void SwitchInput::Prime(){
    robot_turn::axis=0;
    aim_late_ms_=0;
    HidMouseState mouse{};blocked_mouse_.Prime(0);if(hidGetMouseStates(&mouse,1)){mouse_sample_=mouse.sampling_number;mouse_known_=true;blocked_mouse_.Prime(mouse.buttons&7);}
    HidKeyboardState keyboard{};blocked_keyboard_.Prime({});if(hidGetKeyboardStates(&keyboard,1)){keyboard_sample_=keyboard.sampling_number;keyboard_known_=true;blocked_keyboard_.Prime(Keyboard(keyboard).keys);}
    HidTouchScreenState touch{};blocked_touch_.Prime(0);if(switch_hid::ReadTouch(&touch,1)){touch_sample_=touch.sampling_number;touch_known_=true;blocked_touch_.Prime(touch.count>0?1:0);}
    const auto pad=switch_hid::SamplePad(pad_);
    pad_input_.Prime(pad.source,pad.buttons,
        platform::stick_axis::OutsideDeadzone(pad.left.x,pad.left.y,PointerDeadzone),
        RobotAimDisplaced({pad.right.x,pad.right.y}));
    touching_=false;battle_touch_=false;touch_wait_release_=false;touch_gesture_.Cancel();pinch_zoom_.Cancel();zoom_repeat_.Reset();camera_motion::Reset();last_ms_=Milliseconds64();pointer_x_=float(router_.X());pointer_y_=float(router_.Y());
}
void SwitchInput::Focus(bool active){if(attached_ && router_.Active()!=active){Prime();router_.Focus(active);}}
void SwitchInput::Resumed(){
    if(!attached_ || !router_.Active())return;
    Prime();
    router_.ReleaseHeldInput();
    platform::diagnostics::Event(platform::diagnostics::Category::Input,
        platform::diagnostics::Level::Info,"battle_input_resumed");
}
void SwitchInput::CancelHeldInput(){
    if(!attached_)throw std::logic_error("native input reset requires an attached window");
    const bool active=router_.Active();router_.Reset();Prime();router_.Focus(active);
}
void SwitchInput::ConstrainToExtent(unsigned width,unsigned height){
    if(!attached_)throw std::logic_error("native cursor constraint requires attached input");
    const auto x=router_.X(),y=router_.Y();router_.Extent(width,height);
    pointer_x_=float(router_.X());pointer_y_=float(router_.Y());cursor_.Position(router_.X(),router_.Y());
    aim_late_ms_=0;
    if(x!=router_.X() || y!=router_.Y())sink_.Move(router_.X(),router_.Y());
}
void SwitchInput::Warp(int x,int y,unsigned width,unsigned height){
    if(!attached_)throw std::logic_error("native cursor warp requires attached input");
    router_.Extent(width,height);router_.Warp(x,y);pointer_x_=float(router_.X());pointer_y_=float(router_.Y());cursor_.Position(router_.X(),router_.Y());restore_position_=false;aim_late_ms_=0;
}
bool SwitchInput::SampleRobotAimForDisplay(unsigned width,unsigned height,bool active,int& x,int& y){
    if(!attached_ || !active || !width || !height || !router_.Active() || !DirectRobot() ||
       (g_MatrixMap->m_Flags&MMFLAG_DIALOG_MODE))return false;
    auto pad=pad_;
    const auto sample=switch_hid::SamplePad(pad);
    if(!pad_input_.CanSampleRight(sample.source) ||
       !pad_context_.CanSampleRight(ResolveBattlePadContext(false,g_MatrixMap,true)))return false;
    const auto stick=sample.right;
    const auto now=Milliseconds64();
    const auto since=aim_late_ms_?aim_late_ms_:last_ms_;
    const auto motion=RobotAimMotion({stick.x,stick.y},float(std::min<std::uint64_t>(now-since,100)),
        platform::controller_profiles::RobotAimSensitivity());
    // Retain the integrated position for the next input poll without sending
    // mouse or game callbacks from inside the renderer.
    aim_origin_x_=router_.X();aim_origin_y_=router_.Y();aim_late_ms_=now;
    pointer_x_=std::clamp(pointer_x_+motion.x,0.f,float(width-1));
    pointer_y_=std::clamp(pointer_y_+motion.y,0.f,float(height-1));
    x=int(pointer_x_);y=int(pointer_y_);
    return true;
}
void SwitchInput::Poll(unsigned width,unsigned height,bool active){
    if(!attached_)throw std::logic_error("native input not attached");
    router_.Extent(width,height);
    if(restore_position_){const auto position=cursor_.Read();router_.Warp(position.x,position.y);restore_position_=false;}
    Focus(active);const auto now=Milliseconds64();
    const auto elapsed=std::min<std::uint64_t>(now-last_ms_,100);last_ms_=now;
    HidMouseState mouse[17];const auto mice=hidGetMouseStates(mouse,17);
    hid_history::VisitNewSamples(std::span<const HidMouseState>{mouse,mice},mouse_sample_,mouse_known_,[&](const HidMouseState& value){Sample sample;
        if(value.attributes&HidMouseAttribute_IsConnected){sample.buttons=blocked_mouse_.Filter(value.buttons&7);sample.point=value.delta_x || value.delta_y;
            sample.x=int(std::clamp<std::int64_t>(std::int64_t(router_.X())+value.delta_x,0,width-1));
            sample.y=int(std::clamp<std::int64_t>(std::int64_t(router_.Y())+value.delta_y,0,height-1));sample.wheel=value.wheel_delta_y;}
        router_.Feed(Source::Mouse,sample,now);});
    if(!mice)router_.Feed(Source::Mouse,{},now);
    HidKeyboardState keyboard[17];const auto keyboards=hidGetKeyboardStates(keyboard,17);
    hid_history::VisitNewSamples(std::span<const HidKeyboardState>{keyboard,keyboards},keyboard_sample_,keyboard_known_,[&](const HidKeyboardState& value){auto sample=Keyboard(value);
        sample.keys=blocked_keyboard_.Filter(sample.keys);
        router_.Feed(Source::Keyboard,sample,now);});
    if(!keyboards)router_.Feed(Source::Keyboard,{},now);
    HidTouchScreenState touch[17];const auto touches=switch_hid::ReadTouch(touch,17);
    int pan_x=0,pan_y=0,pinch_steps=0;bool battle_touch_output=battle_touch_;
    const auto cancel_touch=[&]{
        if(touching_ && !battle_touch_)router_.Feed(Source::Touch,{},now);
        touching_=false;touch_wait_release_=true;touch_gesture_.Cancel();pinch_zoom_.Cancel();
        pan_x=pan_y=pinch_steps=0;
    };
    hid_history::VisitNewSamples(std::span<const HidTouchScreenState>{touch,touches},touch_sample_,touch_known_,[&](const HidTouchScreenState& value){
        if(value.count<0 || value.count>16)throw std::runtime_error("invalid native touch count");
        auto* ui=CurrentUiTarget();
        const auto* dialog=!ui && g_MatrixMap?g_MatrixMap->m_DialogModeName:nullptr;
        if(touching_ && battle_touch_ && (ui || dialog!=touch_dialog_ || router_.PointerButtonsHeld()))cancel_touch();
        if(!value.count){
            blocked_touch_.Filter(0);touch_wait_release_=false;
            pinch_zoom_.Cancel();
            if(touching_ && battle_touch_ && touch_gesture_.End()){
                const auto point=touch_input::MapScreenPoint(touch_x_,touch_y_,width,height);
                if(point)DispatchBattleTap(router_,point->x,point->y,now);
            }
            if(touching_ && !battle_touch_)router_.Feed(Source::Touch,{},now);
            touching_=false;return;
        }
        if(!blocked_touch_.Filter(1) || touch_wait_release_)return;
        if(pinch_zoom_.Active() || (value.count>=2 && !ui && !dialog && !DirectRobot())){
            if(value.count!=2 || ui || dialog || DirectRobot() || router_.PointerButtonsHeld()){
                cancel_touch();return;
            }
            const auto& first=value.touches[0];
            const auto& second=value.touches[1];
            if(!touch_input::MapScreenPoint(first.x,first.y,width,height) ||
               !touch_input::MapScreenPoint(second.x,second.y,width,height)){
                cancel_touch();return;
            }
            if(!pinch_zoom_.Active()){
                // A second finger cancels the pending tap/drag. No click may
                // be generated when either finger lifts after a pinch.
                if(touching_ && !battle_touch_){cancel_touch();return;}
                touch_gesture_.Cancel();touching_=false;battle_touch_=true;
                battle_touch_output=true;pan_x=pan_y=0;
                pinch_first_=first.finger_id;pinch_second_=second.finger_id;
                pinch_zoom_.Begin(first.x,first.y,second.x,second.y);
            }else if((first.finger_id==pinch_first_ && second.finger_id==pinch_second_) ||
                     (first.finger_id==pinch_second_ && second.finger_id==pinch_first_)){
                pinch_steps=std::clamp(pinch_steps+pinch_zoom_.Move(first.x,first.y,second.x,second.y),-3,3);
            }else cancel_touch();
            return;
        }
        int index=0;
        if(touching_){
            while(index<value.count && value.touches[index].finger_id!=touch_id_)++index;
            if(index==value.count){cancel_touch();return;}
        }
        const auto& finger=value.touches[index];
        const auto point=touch_input::MapScreenPoint(finger.x,finger.y,width,height);
        if(!point){cancel_touch();return;}
        if(!touching_){
            // A finger that starts in a canvas border or during another
            // source's press must lift before it can activate a control.
            if(router_.PointerButtonsHeld() || (ui && !ui->ContainsOutputPoint(point->x,point->y))){
                cancel_touch();return;
            }
            touching_=true;touch_id_=finger.finger_id;battle_touch_=!ui;touch_dialog_=dialog;
            battle_touch_output=battle_touch_;
            if(battle_touch_)touch_gesture_.Begin(finger.x,finger.y);
        }
        touch_x_=finger.x;touch_y_=finger.y;
        if(battle_touch_){
            const auto motion=touch_gesture_.Move(touch_x_,touch_y_);pan_x+=motion.dx;pan_y+=motion.dy;
        }else{
            Sample sample;sample.point=true;sample.x=point->x;sample.y=point->y;sample.buttons=1;
            router_.Feed(Source::Touch,sample,now);
        }
    });
    if(!touches){if(pinch_zoom_.Active())touch_wait_release_=true;touching_=false;touch_gesture_.Cancel();pinch_zoom_.Cancel();router_.Feed(Source::Touch,{},now);battle_touch_output=false;}
    if(battle_touch_output){Sample swipe;
        auto scroll=[&](bool condition,EKeyAction action){if(condition){const auto key=g_Config.m_KeyActions[action];if(key)swipe.keys.set(key);}};
        const auto directions=PanToCamera(pan_x,pan_y);
        scroll(directions.left,KA_SCROLL_LEFT);scroll(directions.right,KA_SCROLL_RIGHT);
        scroll(directions.up,KA_SCROLL_UP);scroll(directions.down,KA_SCROLL_DOWN);
        swipe.wheel=pinch_steps;
        router_.Feed(Source::Touch,swipe,now);
    }
    const auto pad=switch_hid::SamplePad(pad_);
    const auto filtered=pad_input_.Update(pad.source,pad.buttons,
        platform::stick_axis::OutsideDeadzone(pad.left.x,pad.left.y,PointerDeadzone),
        RobotAimDisplaced({pad.right.x,pad.right.y}));
    if(filtered.source_changed){
        zoom_repeat_.Reset();aim_late_ms_=0;
        platform::diagnostics::Eventf(platform::diagnostics::Category::Input,platform::diagnostics::Level::Info,
            "battle_controller_changed","connected=%u style=%u sources=%u",
            static_cast<unsigned>(pad.source.connected),static_cast<unsigned>(pad.source.style),
            static_cast<unsigned>(pad.source.ports_and_styles));
    }
    const bool ui=CurrentUiTarget()!=nullptr;
    const auto context=ResolveBattlePadContext(ui,g_MatrixMap,DirectRobot());
    const bool direct_robot=context==BattlePadContext::DirectRobot;
    const bool left_displaced=filtered.left_allowed &&
        platform::stick_axis::OutsideDeadzone(pad.left.x,pad.left.y,PointerDeadzone);
    const bool right_displaced=filtered.right_allowed && RobotAimDisplaced({pad.right.x,pad.right.y});
    const auto accepted=pad_context_.Filter(context,filtered.buttons,left_displaced,right_displaced);
    const auto buttons=accepted.buttons;
    const auto pressed=[buttons](std::uint64_t mask){return (buttons&mask)!=0;};
    const auto left_stick=filtered.left_allowed && accepted.left_allowed?pad.left:HidAnalogStickState{};
    const auto right_stick=filtered.right_allowed && accepted.right_allowed?pad.right:HidAnalogStickState{};
    robot_turn::axis=active && direct_robot?
        robot_turn::TurnFraction(left_stick.x,platform::controller_profiles::RobotTurnSensitivity()):0.f;
    const auto battle_sticks=MapBattleSticks({left_stick.x,left_stick.y},{right_stick.x,right_stick.y},direct_robot);
    auto controller=MapBattlePad({
        .a=pressed(HidNpadButton_A),.b=pressed(HidNpadButton_B),
        .x=pressed(HidNpadButton_X),.y=pressed(HidNpadButton_Y),
        .plus=pressed(HidNpadButton_Plus),.minus=pressed(HidNpadButton_Minus),
        .l=pressed(HidNpadButton_L),.r=pressed(HidNpadButton_R),
        .zl=pressed(HidNpadButton_ZL),.zr=pressed(HidNpadButton_ZR),
        .left=pressed(HidNpadButton_Left),.right=pressed(HidNpadButton_Right),
        .up=pressed(HidNpadButton_Up),.down=pressed(HidNpadButton_Down)},battle_sticks,context,g_Config);
    if(ui || context==BattlePadContext::ConfirmDialog)zoom_repeat_.Reset();
    else controller.wheel=zoom_repeat_.Update(pressed(HidNpadButton_StickR),pressed(HidNpadButton_StickL),now);
    // The main Rangers port uses the left stick for its UI pointer. Keep the
    // right stick available too, and retain its separate battle mapping.
    StickPoint stick=battle_sticks.pointer;
    if(ui){
        if(!platform::stick_axis::OutsideDeadzone(stick.x,stick.y,PointerDeadzone))stick={right_stick.x,right_stick.y};
    }
    const bool commit_aim=aim_late_ms_ && aim_late_ms_<=now && active && direct_robot &&
        !(g_MatrixMap->m_Flags&MMFLAG_DIALOG_MODE) && aim_origin_x_==router_.X() && aim_origin_y_==router_.Y();
    const auto aim_elapsed=commit_aim?std::min<std::uint64_t>(now-aim_late_ms_,100):elapsed;
    aim_late_ms_=0;
    if(!commit_aim && (int(pointer_x_)!=router_.X() || int(pointer_y_)!=router_.Y())){
        pointer_x_=float(router_.X());pointer_y_=float(router_.Y());}
    const auto motion=direct_robot?RobotAimMotion(stick,float(aim_elapsed),platform::controller_profiles::RobotAimSensitivity()):
        AimMotion{PointerAxis(stick.x)*float(elapsed)*0.8f,-PointerAxis(stick.y)*float(elapsed)*0.8f};
    if(active && (commit_aim || motion.x!=0 || motion.y!=0)){
        pointer_x_=std::clamp(pointer_x_+motion.x,0.f,float(width-1));
        pointer_y_=std::clamp(pointer_y_+motion.y,0.f,float(height-1));
        controller.point=true;controller.x=int(pointer_x_);controller.y=int(pointer_y_);}
    router_.Feed(Source::Pad,controller,now);
    const auto resulting_context=ResolveBattlePadContext(CurrentUiTarget()!=nullptr,g_MatrixMap,DirectRobot());
    const bool changed=pad_context_.Rebase(resulting_context,filtered.buttons,left_displaced,right_displaced);
    if(changed){
        router_.Feed(Source::Pad,{},now);
        robot_turn::axis=0;
        zoom_repeat_.Reset();
    }
    if(active && !changed && context==BattlePadContext::Battle){
        auto keyboard=[&](EKeyAction primary,EKeyAction alternate){
            const auto a=g_Config.m_KeyActions[primary],b=g_Config.m_KeyActions[alternate];
            return (a && router_.SourceHasKey(Source::Keyboard,unsigned(a))) || (b && router_.SourceHasKey(Source::Keyboard,unsigned(b)));
        };
        // Match the original MOUSE_BORDER (4 pixels): a physical pointer at
        // the edge or a keyboard/D-pad direction retains original speed.
        constexpr int edge=4;const auto x=router_.X(),y=router_.Y();
        camera_motion::Input input{right_stick.x,right_stick.y,pan_x,pan_y,{
            bool(buttons&HidNpadButton_Left)||keyboard(KA_SCROLL_LEFT,KA_SCROLL_LEFT_ALT)||x<edge,
            bool(buttons&HidNpadButton_Right)||keyboard(KA_SCROLL_RIGHT,KA_SCROLL_RIGHT_ALT)||x>int(width)-edge,
            bool(buttons&HidNpadButton_Up)||keyboard(KA_SCROLL_UP,KA_SCROLL_UP_ALT)||y<edge,
            bool(buttons&HidNpadButton_Down)||keyboard(KA_SCROLL_DOWN,KA_SCROLL_DOWN_ALT)||y>int(height)-edge}};
        camera_motion::Set(input);
    }else camera_motion::Reset();
    router_.Repeat(now);cursor_.Position(router_.X(),router_.Y());
}
}
