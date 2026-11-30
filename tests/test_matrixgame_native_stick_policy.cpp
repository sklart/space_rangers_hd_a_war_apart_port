#include "../port/matrixgame/native-engine/native_stick_policy.hpp"
#include "../port/switch/platform/menu_shortcut_suffix.hpp"
#include "../port/switch/platform/robot_turn_sensitivity.hpp"
#include <cassert>
#include <cmath>
using srhd_awa::matrixgame::native_input::CameraScroll;
using srhd_awa::matrixgame::native_input::MapBattleSticks;
int main(){
 auto d=CameraScroll({12000,-12000});assert(!d.left&&!d.right&&!d.up&&!d.down);
 d=CameraScroll({-12001,12001});assert(d.left&&d.up&&!d.right&&!d.down);
 d=CameraScroll({32767,-32767});assert(d.right&&d.down&&!d.left&&!d.up);
 d=CameraScroll({0,0});assert(!d.left&&!d.right&&!d.up&&!d.down);
 const auto split=MapBattleSticks({1234,-4321},{-20000,20000});
 assert(split.pointer.x==1234 && split.pointer.y==-4321 && split.camera.left && split.camera.up);
 const auto independent=MapBattleSticks({-30000,30000},{0,0});
 assert(independent.pointer.x==-30000 && !independent.camera.left && !independent.camera.up);
 const auto robot=MapBattleSticks({-30000,30000},{14000,-15000},true);
 assert(robot.robot.left && robot.robot.up && !robot.robot.right && !robot.robot.down);
 assert(robot.pointer.x==14000 && robot.pointer.y==-15000);
 assert(!robot.camera.left && !robot.camera.right && !robot.camera.up && !robot.camera.down);
 const auto aim=MapBattleSticks({0,0},{-32767,32767},true);
 assert(!aim.robot.left && !aim.robot.up && aim.pointer.x==-32767 && aim.pointer.y==32767);
 using srhd_awa::matrixgame::native_input::RobotAimMotion;
 assert(RobotAimMotion({2000,2000},16).x==0.f);
 const auto precise=RobotAimMotion({4000,0},16);
 assert(precise.x>0.f && precise.x<1.f && precise.y==0.f);
 const auto fast=RobotAimMotion({32767,0},100);
 assert(std::abs(fast.x-160.f)<.01f);
 const auto diagonal=RobotAimMotion({32767,32767},100);
 assert(std::abs(std::hypot(diagonal.x,diagonal.y)-fast.x)<.01f && diagonal.y<0.f);
 assert(std::abs(2*RobotAimMotion({32767,0},50).x-fast.x)<.01f);
 const auto middle=RobotAimMotion({18134,0},100).x;
 assert(middle>40.f && middle<42.f);
 assert(RobotAimMotion({8000,0},125).x<12.f);
 assert(RobotAimMotion({24000,0},100).x>middle);
 using srhd_awa::platform::MenuCaptionWithoutShortcut;
 assert(MenuCaptionWithoutShortcut(u"Exit to menu (E)")==u"Exit to menu");
 assert(MenuCaptionWithoutShortcut(u"Выход в меню (В)")==u"Выход в меню");
 assert(MenuCaptionWithoutShortcut(u"Назад (Esc) ")==u"Назад");
 assert(MenuCaptionWithoutShortcut(u"New Game (Hard)")==u"New Game (Hard)");
 assert(MenuCaptionWithoutShortcut(u"Save ()")==u"Save ()");
 assert(MenuCaptionWithoutShortcut(L"CONTINUE (ESC)")==L"CONTINUE");
 assert(MenuCaptionWithoutShortcut(L"продолжить (esc)")==L"продолжить");
 using namespace srhd_awa::platform::robot_turn;
 assert(ParseSensitivity(u"")==35 && ParseSensitivity(u"45")==45);
 assert(ParseSensitivity(u"0")==10 && ParseSensitivity(u"999")==100 && ParseSensitivity(u"40x")==35);
 assert(TurnFraction(12000,35)==0 && TurnFraction(-12000,35)==0);
 assert(std::abs(TurnFraction(32767,35)-.35f)<.0001f);
 assert(std::abs(TurnFraction(-32768,35)+.35f)<.0001f);
 assert(TurnFraction(20000,35)>0 && TurnFraction(20000,35)<TurnFraction(30000,35));
}
