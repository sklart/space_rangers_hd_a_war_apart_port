// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "native_input.hpp"
#include "../../switch/platform/touch_input.hpp"
#include <algorithm>
#include <cmath>
namespace srhd_awa::matrixgame::native_input {
struct TouchPanDirections{bool left{},right{},up{},down{};};
inline TouchPanDirections PanToCamera(int dx,int dy)noexcept{return {dx>0,dx<0,dy>0,dy<0};}
inline void DispatchBattleTap(Router& router,int x,int y,std::uint64_t time){
    if(router.PointerButtonsHeld())return;
    Sample tap;
    tap.point=true;tap.x=x;tap.y=y;tap.buttons=1;
    router.Feed(Source::Touch,tap,time);
    router.Feed(Source::Touch,{},time);
}
// Single-finger battle gesture: a tap clicks on release; a drag pans instead.
class TouchGesture {
    bool active_{},dragging_{};int start_x_{},start_y_{},last_x_{},last_y_{};
public:
    static constexpr int DragThreshold=platform::touch_input::DragThreshold;
    struct Motion{int dx{},dy{};};
    void Begin(int x,int y)noexcept{active_=true;dragging_=false;start_x_=last_x_=x;start_y_=last_y_=y;}
    Motion Move(int x,int y)noexcept{
        if(!active_)return {};
        if(platform::touch_input::UpdateDrag(dragging_,start_x_,start_y_,x,y)==platform::touch_input::DragUpdate::Started){
            last_x_=start_x_;last_y_=start_y_;
        }
        const Motion motion=dragging_?Motion{x-last_x_,y-last_y_}:Motion{};
        last_x_=x;last_y_=y;return motion;
    }
    bool End()noexcept{const bool tap=active_ && !dragging_;active_=dragging_=false;return tap;}
    void Cancel()noexcept{active_=dragging_=false;}
};
class PinchZoom {
    bool active_{};
    float distance_{};
    static float Distance(int ax,int ay,int bx,int by) noexcept {
        return std::hypot(float(ax-bx),float(ay-by));
    }
public:
    static constexpr float StepPixels=32.f;
    void Begin(int ax,int ay,int bx,int by) noexcept {
        active_=true;distance_=Distance(ax,ay,bx,by);
    }
    int Move(int ax,int ay,int bx,int by) noexcept {
        if(!active_)return 0;
        const auto distance=Distance(ax,ay,bx,by);
        const int steps=std::clamp(int((distance-distance_)/StepPixels),-3,3);
        distance_+=steps*StepPixels;
        return steps;
    }
    bool Active() const noexcept {return active_;}
    void Cancel() noexcept {active_=false;distance_=0;}
};
class ZoomRepeat {
    int direction_{};std::uint64_t last_{};
public:
    static constexpr std::uint64_t RepeatMs=220;
    int Update(bool zoom_in,bool zoom_out,std::uint64_t now)noexcept{
        const int direction=int(zoom_in)-int(zoom_out);
        if(!direction){direction_=0;last_=0;return 0;}
        if(direction!=direction_ || now<last_){
            direction_=direction;last_=now;return direction;
        }
        if(now-last_>=RepeatMs){last_=now;return direction;}
        return 0;
    }
    void Reset()noexcept{direction_=0;last_=0;}
};
}
