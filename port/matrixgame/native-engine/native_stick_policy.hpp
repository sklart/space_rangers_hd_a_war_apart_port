// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
namespace srhd_awa::matrixgame::native_input {
struct StickPoint {int x{},y{};};
struct AimMotion {float x{},y{};};
inline AimMotion RobotAimMotion(StickPoint stick,float elapsed_ms)noexcept {
 const float x=static_cast<float>(stick.x),y=static_cast<float>(stick.y);
 const float magnitude=std::sqrt(x*x+y*y);
 constexpr float deadzone=3500.f,maximum=32767.f;
 if(magnitude<=deadzone)return {};
 const float deflection=std::min(1.f,(magnitude-deadzone)/(maximum-deadzone));
 // Soften corrections around the center without slowing a full-screen sweep.
 const float distance=1.6f*deflection*(.35f+.65f*deflection*deflection)*elapsed_ms/magnitude;
 return {x*distance,-y*distance};
}
struct ScrollDirections {bool left{},right{},up{},down{};};
inline constexpr int CameraDeadzone=12000;
inline ScrollDirections CameraScroll(StickPoint right)noexcept {
 return {right.x < -CameraDeadzone,right.x > CameraDeadzone,
         right.y > CameraDeadzone,right.y < -CameraDeadzone};
}
struct BattleSticks {StickPoint pointer;ScrollDirections camera;ScrollDirections robot;};
inline BattleSticks MapBattleSticks(StickPoint left,StickPoint right,bool direct_robot=false)noexcept {
 if(direct_robot)return {right,{},CameraScroll(left)};
 return {left,CameraScroll(right),{}};
}
}
