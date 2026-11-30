// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
namespace srhd_awa::matrixgame::native_input::camera_motion {
enum Direction:unsigned {Left,Right,Up,Down,Count};
struct Input {int stick_x{},stick_y{},touch_x{},touch_y{};std::array<bool,Count> unscaled{};};
struct State {std::array<float,Count> strength{1,1,1,1};std::array<bool,Count> controlled{};};
inline State Compute(const Input& in)noexcept{
    auto stick=[](int value){
        constexpr int deadzone=12000,max_stick=32767;
        const auto wide=std::int64_t(value);const auto magnitude=std::min(wide<0?-wide:wide,std::int64_t(max_stick));
        if(magnitude<=deadzone)return 0.f;
        const float t=float(magnitude-deadzone)/float(max_stick-deadzone);
        return 0.08f+0.42f*t*t;
    };
    auto touch=[](int value){if(!value)return 0.f;const auto wide=std::int64_t(value);return std::min(0.4f,0.08f+float(wide<0?-wide:wide)*0.004f);};
    const std::array<float,Count> candidate{
        std::max(in.stick_x<0?stick(in.stick_x):0.f,in.touch_x>0?touch(in.touch_x):0.f),
        std::max(in.stick_x>0?stick(in.stick_x):0.f,in.touch_x<0?touch(in.touch_x):0.f),
        std::max(in.stick_y>0?stick(in.stick_y):0.f,in.touch_y>0?touch(in.touch_y):0.f),
        std::max(in.stick_y<0?stick(in.stick_y):0.f,in.touch_y<0?touch(in.touch_y):0.f)};
    State out;
    for(unsigned i=0;i<Count;++i)if(candidate[i]>0 && !in.unscaled[i]){out.controlled[i]=true;out.strength[i]=candidate[i];}
    return out;
}
inline State current;
inline void Reset()noexcept{current=State{};}
inline void Set(const Input& input)noexcept{current=Compute(input);}
inline float Scale(Direction direction,float elapsed_ms)noexcept{
    const auto i=unsigned(direction);if(i>=Count || !current.controlled[i])return 1.f;
    const float frame_factor=elapsed_ms>40.f?40.f/elapsed_ms:1.f;
    return current.strength[i]*frame_factor;
}
}
