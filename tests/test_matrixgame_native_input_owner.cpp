// SPDX-License-Identifier: GPL-2.0-or-later
#include "../port/matrixgame/native-engine/native_input_gate.hpp"
#include "../port/matrixgame/native-engine/rangers_input_queue.hpp"
#include "../port/matrixgame/native-engine/applet_window_lifecycle.hpp"
#include "../port/switch/platform/controller_connection.hpp"
#include <cassert>
#include <cstdio>
namespace m=srhd_awa::matrixgame;
namespace applet=m::applet_window;
namespace {
struct AppletBackend final:applet::Backend {
    std::optional<applet::Event> pending;
    void Start()override{}
    void Stop()noexcept override{}
    applet::Event Read()override{return {applet::Focus::Foreground};}
    bool Next(applet::Event& event)override{
        if(!pending)return false;
        event=*pending;
        pending.reset();
        return true;
    }
    void Wait()override{assert(false);}
    void SetVisible(bool)override{}
    std::uint32_t RestoreVisible(bool)noexcept override{return 0;}
};

struct AppletObserver final:applet::Observer {
    explicit AppletObserver(m::native_input::Router& input):router(input){}
    m::native_input::Router& router;
    unsigned focus_changes{},resumes{},exits{};
    void FocusChanged(bool active)override{++focus_changes;router.Focus(active);}
    void Resumed()override{++resumes;router.ReleaseHeldInput();}
    void Exit()noexcept override{++exits;}
};

void CheckAppletResume(){
    m::RangersInputQueue queue(1280,720,1280,720);
    m::native_input::Router router(queue);
    router.Extent(1280,720);
    router.Warp(640,360);
    queue.Clear();
    AppletBackend backend;
    AppletObserver observer(router);
    applet::Lifecycle lifecycle(backend,observer,true);
    lifecycle.Attach();

    m::native_input::Sample key,mouse;
    key.keys.set('W');
    mouse.buttons=1;
    router.Feed(m::native_input::Source::Keyboard,key,10);
    router.Feed(m::native_input::Source::Mouse,mouse,10);
    assert(queue.KeyHeld('W') && queue.KeyHeld(1));
    queue.Take();
    queue.Take();
    backend.pending=applet::Event{applet::Focus::Foreground,false,true};
    lifecycle.Update();
    assert(lifecycle.Drawable() && router.Active());
    assert(observer.focus_changes==1 && observer.resumes==1);
    assert(!queue.KeyHeld('W') && !queue.KeyHeld(1) && queue.Pending()==2);
    assert(queue.Take()->message==m::RangersInputQueue::KeyUp);
    assert(queue.Take()->message==0x202); // Left mouse up.
    router.Repeat(1000);
    assert(!queue.Take());

    backend.pending=applet::Event{applet::Focus::Background};
    lifecycle.Update();
    assert(!router.Active());
    backend.pending=applet::Event{applet::Focus::Background,false,true};
    lifecycle.Update();
    assert(!router.Active() && observer.resumes==1);
    backend.pending=applet::Event{applet::Focus::Foreground,false,true};
    lifecycle.Update();
    assert(router.Active() && observer.focus_changes==3 && observer.resumes==1);
    router.Feed(m::native_input::Source::Keyboard,key,1010);
    assert(queue.KeyHeld('W') && queue.Take()->message==m::RangersInputQueue::KeyDown);

    backend.pending=applet::Event{applet::Focus::Foreground,true,true};
    bool exited=false;
    try { lifecycle.Update(); } catch(const applet::ExitRequested&) { exited=true; }
    assert(exited && observer.exits==1 && observer.resumes==1);
}

void CheckControllerReconnect(){
    namespace platform=srhd_awa::platform;
    constexpr platform::ControllerSource handheld{platform::ControllerStyle::Handheld,1,true};
    constexpr platform::ControllerSource both{platform::ControllerStyle::Handheld,7,true};
    constexpr platform::ControllerSource disconnected{platform::ControllerStyle::Unsupported,0,false};
    platform::ControllerReconnectGate input;
    input.Prime(handheld,1,false,true);
    auto sample=input.Update(handheld,3,false,true);
    assert(sample.buttons==2 && sample.right_allowed && !sample.source_changed);
    assert(input.CanSampleRight(handheld) && !input.CanSampleRight(both));

    sample=input.Update(both,3,true,true);
    assert(sample.source_changed && sample.buttons==0 && !sample.left_allowed && !sample.right_allowed);
    assert(!input.CanSampleRight(both));
    sample=input.Update(both,7,false,true);
    assert(sample.buttons==4 && sample.left_allowed && !sample.right_allowed);
    sample=input.Update(both,0,true,false);
    assert(sample.left_allowed && sample.right_allowed && input.CanSampleRight(both));
    sample=input.Update(both,3,true,true);
    assert(sample.buttons==3 && sample.left_allowed && sample.right_allowed);

    sample=input.Update(disconnected,3,true,true);
    assert(sample.source_changed && sample.buttons==0 && !sample.left_allowed && !sample.right_allowed);
    input.Prime(handheld,2,true,true); // Changed while the game was unfocused.
    sample=input.Update(handheld,2,true,true);
    assert(sample.buttons==0 && !sample.left_allowed && !sample.right_allowed);
    input.Update(handheld,0,false,false);
    assert(input.Update(handheld,2,true,true).buttons==2);
}
}
int main(){
 CheckAppletResume();
 CheckControllerReconnect();
 for(unsigned initial=0;initial<256;++initial)for(unsigned next=0;next<256;++next){
  m::native_input::HeldUntilRelease<unsigned> gate;gate.Prime(initial);
  assert(gate.Filter(next)==(next&~initial));
  assert(gate.Filter(next)==(next&~initial));
  assert(gate.Filter(0)==0 && gate.Filter(next)==next);
 }
 m::native_input::HeldUntilRelease<std::bitset<256>> keys;std::bitset<256> held;held.set(255);held.set(17);keys.Prime(held);
 auto next=held;next.set('A');assert(keys.Filter(next).count()==1 && keys.Filter(next)['A']);
 keys.Filter({});assert(keys.Filter(next)==next);
 m::RangersInputQueue q(1024,768,1280,720);m::native_input::Router router(q);router.Extent(1280,720);router.Warp(640,360);
 assert(router.X()==640 && router.Y()==360 && q.Position()==std::pair(512,384));
 for(int y=0;y<768;++y)for(int x=0;x<1024;++x){auto physical=q.PhysicalPoint(x,y);q.Move(physical.first,physical.second);auto logical=q.Position();assert(std::abs(logical.first-x)<=1 && std::abs(logical.second-y)<=1);}
 q.Geometry(1024,768,1920,1080);assert(!q.Take());auto p=q.PhysicalPoint(512,384);q.Move(p.first,p.second);assert(q.Position()==std::pair(512,384));
 std::puts("NATIVE_INPUT_OWNER_PRIMITIVES held_release_65536_cases=PASS keyboard_high_bits=PASS router_warp=PASS all_canvas_warp_points=PASS geometry_change=PASS applet_resume=PASS controller_reconnect=PASS");
}
