#include "native_touch_gesture.hpp"
#include "native_input.hpp"
#include <cassert>
#include <cstdio>
using namespace srhd_awa::matrixgame::native_input;
struct TestSink:Sink{
 unsigned downs{},ups{},doubles{},wheel{};std::bitset<256> held;
 void Key(bool down,std::uint8_t k)override{held[k]=down;}
 void Move(int,int)override{}
 void Mouse(Button b,int,int,int)override{if(b==Button::Down)++downs;if(b==Button::Up)++ups;if(b==Button::Double)++doubles;if(b==Button::Wheel)++wheel;}
 void ReconcileMouseKeys(const std::bitset<256>&,unsigned)noexcept override{}
};
int main(){
 using srhd_awa::platform::touch_input::MapScreenPoint;
 for(const auto [width,height]:{std::pair{640,360},std::pair{1280,720},std::pair{1920,1080}}){
  const auto center=MapScreenPoint(640,360,width,height);
  assert(center && center->x==width/2 && center->y==height/2);
  const auto edge=MapScreenPoint(1279,719,width,height);
  assert(edge && edge->x>=width-2 && edge->x<width && edge->y>=height-2 && edge->y<height);
 }
 assert(!MapScreenPoint(1280,10,1280,720) && !MapScreenPoint(5,720,1280,720));
 assert(!MapScreenPoint(0,0,0,720));
 TouchGesture g;g.Begin(100,100);auto m=g.Move(105,107);assert(!m.dx && !m.dy && g.End());
 g.Begin(100,100);m=g.Move(120,94);assert(m.dx==20 && m.dy==-6);
 auto dirs=PanToCamera(m.dx,m.dy);assert(dirs.left && dirs.down && !dirs.right && !dirs.up);
 m=g.Move(115,110);assert(m.dx==-5 && m.dy==16);dirs=PanToCamera(m.dx,m.dy);assert(dirs.right && dirs.up);
 assert(!g.End());g.Begin(2,3);g.Cancel();assert(!g.End());
 g.Begin(100,100);m=g.Move(89,89);assert(!m.dx && !m.dy);
 m=g.Move(100,88);assert(m.dx==0 && m.dy==-12);
 m=g.Move(100,100);assert(m.dx==0 && m.dy==12 && !g.End());
 PinchZoom pinch;pinch.Begin(100,100,200,100);
 assert(pinch.Active() && pinch.Move(100,100,220,100)==0);
 assert(pinch.Move(100,100,232,100)==1);
 assert(pinch.Move(232,100,100,100)==0);
 assert(pinch.Move(100,100,200,100)==-1);
 pinch.Cancel();assert(!pinch.Active() && pinch.Move(100,100,250,100)==0);
 ZoomRepeat zoom;assert(zoom.Update(true,false,1000)==1);assert(!zoom.Update(true,false,1219));
 assert(zoom.Update(true,false,1220)==1);assert(zoom.Update(false,true,1221)==-1);
 assert(!zoom.Update(true,true,1250));assert(zoom.Update(false,true,1260)==-1);
 zoom.Reset();assert(zoom.Update(true,false,5)==1);assert(zoom.Update(true,false,2)==1);
 TestSink sink;Router router(sink);router.Extent(1280,720);router.Focus(true);
 DispatchBattleTap(router,400,300,100);
 assert(sink.downs==1 && sink.ups==1 && router.X()==400 && router.Y()==300);
 Sample click;click.buttons=1;
 router.Feed(Source::Pad,click,110);
 assert(sink.downs==2 && !sink.doubles && router.PointerButtonsHeld());
 DispatchBattleTap(router,900,450,120);
 assert(sink.downs==2 && sink.ups==1 && router.X()==400 && router.Y()==300);
 router.Feed(Source::Pad,{},130);
 assert(sink.ups==2 && !router.PointerButtonsHeld());
 DispatchBattleTap(router,400,300,140);
 assert(sink.downs==3 && sink.ups==3 && !sink.doubles);
 DispatchBattleTap(router,400,300,150);
 assert(sink.downs==3 && sink.ups==4 && sink.doubles==1);

 // A touch drag keeps the pointer and button when another source moves and
 // presses. Releasing the touch does not convert an already held A into a click.
 router.Feed(Source::Touch,click,700);
 Sample pad_during_touch=click;pad_during_touch.point=true;pad_during_touch.x=800;pad_during_touch.y=600;
 router.Feed(Source::Pad,pad_during_touch,710);
 assert(sink.downs==4 && router.X()==400 && router.Y()==300);
 router.Feed(Source::Touch,{},720);
 router.Feed(Source::Pad,pad_during_touch,730);
 assert(sink.ups==5 && sink.downs==4 && !router.PointerButtonsHeld());
 router.Feed(Source::Pad,{},740);
 router.Feed(Source::Pad,pad_during_touch,750);
 assert(sink.downs==5 && router.PointerButtonsHeld() && router.X()==800 && router.Y()==600);
 router.Feed(Source::Pad,{},760);
 Sample pad;pad.keys.set(37);router.Feed(Source::Pad,pad,200);Sample swipe;swipe.keys.set(37);router.Feed(Source::Touch,swipe,200);
 router.Feed(Source::Touch,{},201);assert(sink.held[37]);router.Feed(Source::Pad,{},202);assert(!sink.held[37]);
 Sample z;z.wheel=1;router.Feed(Source::Pad,z,300);assert(sink.wheel==1);
 router.Focus(false);assert(!sink.held.any());
 std::puts("touch scaling and bounds, swipe threshold, source double-click and drag ownership, zoom repeat PASS; CPU ONLY");
}
