// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../../switch/platform/controller_profiles.hpp"
#include "../../switch/platform/stick_axis.hpp"
#include <algorithm>
#include <cmath>
namespace srhd_awa::matrixgame::native_input {
struct StickPoint {int x{},y{};};
inline constexpr int PointerDeadzone=5000;
inline float PointerAxis(int value)noexcept {
 const auto deflection=platform::stick_axis::Deflection<float,false>(value,PointerDeadzone);
 return deflection==0.f?0.f:std::copysign(deflection,float(value));
}
struct AimMotion {float x{},y{};};
inline constexpr float RobotAimDeadzone=3500.f;
inline bool RobotAimDisplaced(StickPoint stick)noexcept {
 const float x=static_cast<float>(stick.x),y=static_cast<float>(stick.y);
 return x*x+y*y>RobotAimDeadzone*RobotAimDeadzone;
}
inline AimMotion RobotAimMotion(StickPoint stick,float elapsed_ms,
                               int sensitivity=platform::controller_profiles::DefaultRobotAimSensitivity)noexcept {
 const float x=static_cast<float>(stick.x),y=static_cast<float>(stick.y);
 const float magnitude=std::sqrt(x*x+y*y);
 constexpr float deadzone=RobotAimDeadzone,maximum=platform::stick_axis::Maximum;
 if(magnitude<=deadzone)return {};
 const float deflection=std::min(1.f,(magnitude-deadzone)/(maximum-deadzone));
 // Soften corrections around the center without slowing a full-screen sweep.
 const float scale=float(platform::controller_profiles::ClampRobotAimSensitivity(sensitivity))*.01f;
 const float distance=1.6f*deflection*(.35f+.65f*deflection*deflection)*elapsed_ms/magnitude*scale;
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
