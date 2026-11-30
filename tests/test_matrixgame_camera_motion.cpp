#include "native_camera_motion.hpp"
#include "native_input.hpp"
#include <cassert>
#include <climits>
#include <cmath>
#include <cstdio>
using namespace srhd_awa::matrixgame::native_input;
namespace m=srhd_awa::matrixgame::native_input::camera_motion;
struct SinkDummy:Sink{void Key(bool,std::uint8_t)override{}void Move(int,int)override{}void Mouse(Button,int,int,int)override{}void ReconcileMouseKeys(const std::bitset<256>&,unsigned)noexcept override{}};
int main(){
 m::Reset();assert(m::Scale(m::Left,100)==1.f);
 m::Input input{};input.stick_x=13000;auto slow=m::Compute(input);assert(slow.controlled[m::Right]);
 input.stick_x=32767;auto fast=m::Compute(input);assert(fast.strength[m::Right]>slow.strength[m::Right] && fast.strength[m::Right]<=0.5f);
 m::Set(input);assert(std::abs(m::Scale(m::Right,100)-0.2f)<0.0001f && m::Scale(m::Left,100)==1.f);
 input.unscaled[m::Right]=true;m::Set(input);assert(m::Scale(m::Right,100)==1.f);
 input={};input.touch_x=15;input.touch_y=-8;m::Set(input);assert(m::Scale(m::Left,16)<1.f && m::Scale(m::Down,16)<1.f && m::Scale(m::Up,16)==1.f);
 input={};input.stick_x=INT_MIN;input.touch_y=INT_MIN;auto extreme=m::Compute(input);assert(extreme.controlled[m::Left] && extreme.controlled[m::Down]);
 m::Reset();assert(m::Scale(m::Left,100)==1.f);
 SinkDummy sink;Router router(sink);router.Extent(100,100);router.Focus(true);Sample pad;pad.keys.set(37);router.Feed(Source::Pad,pad,0);
 assert(!router.SourceHasKey(Source::Keyboard,37) && router.SourceHasKey(Source::Pad,37));
 Sample keyboard;keyboard.keys.set(37);router.Feed(Source::Keyboard,keyboard,1);assert(router.SourceHasKey(Source::Keyboard,37));
 router.Focus(false);assert(!router.SourceHasKey(Source::Keyboard,37));
 std::puts("analog, swipe, frame clamp, keyboard precedence and reset PASS; CPU ONLY");
}
