#include "../port/matrixgame/native-engine/native_stick_policy.hpp"
#include "../port/matrixgame/native-engine/native_camera_motion.hpp"
#include "../port/switch/platform/menu_shortcut_suffix.hpp"
#include "../port/switch/platform/robot_turn_sensitivity.hpp"
#include <cassert>
#include <bit>
#include <cmath>
using srhd_awa::matrixgame::native_input::CameraScroll;
using srhd_awa::matrixgame::native_input::MapBattleSticks;
namespace stick_axis=srhd_awa::platform::stick_axis;
namespace camera=srhd_awa::matrixgame::native_input::camera_motion;

void CompareAxisCurves() {
 using srhd_awa::matrixgame::native_input::PointerAxis;
 using srhd_awa::platform::robot_turn::TurnFraction;
 for (int value = -32768; value <= 32767; ++value) {
    const auto bounded = std::clamp(value, -32767, 32767);
    const auto bounded_magnitude = std::abs(bounded);
    for (int deadzone : {0, 5500, 32766}) {
        const auto expected = bounded_magnitude <= deadzone ? 0.0 :
            double(bounded_magnitude - deadzone) / double(32767 - deadzone);
        assert(stick_axis::Deflection<double>(value, deadzone) == expected);
    }

    const auto magnitude = std::abs(value);
    const auto pointer = magnitude <= 5000 ? 0.f :
        std::copysign(float(magnitude - 5000) / 27767.f, float(value));
    assert(std::bit_cast<std::uint32_t>(PointerAxis(value)) == std::bit_cast<std::uint32_t>(pointer));

    const auto t = float(std::max(0, bounded_magnitude - 12000)) / 20767.f;
    for (int sensitivity : {10, 35, 100}) {
        const auto turn = (bounded < 0 ? -1.f : 1.f) * t * t * float(sensitivity) * .01f;
        assert(std::bit_cast<std::uint32_t>(TurnFraction(value, sensitivity)) ==
               std::bit_cast<std::uint32_t>(turn));
    }
    camera::Input input{};
    input.stick_x = value;
    const auto state = camera::Compute(input);
    const auto direction = value < 0 ? camera::Left : camera::Right;
    assert(state.controlled[direction] == (t > 0.f));
    assert(state.strength[direction] == (t > 0.f ? 0.08f + 0.42f * t * t : 1.f));
 }
}

int main(){
 CompareAxisCurves();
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
 assert(RobotAimMotion({32767,0},100,50).x==fast.x/2);
 assert(RobotAimMotion({32767,0},100,200).x==fast.x*2);
 assert(RobotAimMotion({32767,0},100,0).x==fast.x/4);
 assert(RobotAimMotion({2000,2000},16,200).x==0.f);
 for (const int fps : {10,15,20,30,60}) {
     float x=0.f,y=0.f;
     for (int frame=0;frame<fps;++frame) {
         const auto motion=RobotAimMotion({14000,-19000},1000.f/float(fps),75);
         x+=motion.x;y+=motion.y;
     }
     const auto elapsed=RobotAimMotion({14000,-19000},1000.f,75);
     assert(std::abs(x-elapsed.x)<.001f && std::abs(y-elapsed.y)<.001f);
 }
 using srhd_awa::platform::MenuCaptionWithoutShortcut;
 assert(MenuCaptionWithoutShortcut(u"Exit to menu (E)")==u"Exit to menu");
 assert(MenuCaptionWithoutShortcut(u"Выход в меню (В)")==u"Выход в меню");
 assert(MenuCaptionWithoutShortcut(u"Назад (Esc) ")==u"Назад");
 assert(MenuCaptionWithoutShortcut(u"ЗАГРУЗИТЬ\u00a0(F3)\r\n")==u"ЗАГРУЗИТЬ");
 assert(MenuCaptionWithoutShortcut(u"СОХРАНИТЬ  (F2)")==u"СОХРАНИТЬ");
 assert(MenuCaptionWithoutShortcut(u"Help (F12)")==u"Help");
 assert(MenuCaptionWithoutShortcut(u"Sector (F13)")==u"Sector (F13)");
 assert(MenuCaptionWithoutShortcut(u"New Game (Hard)")==u"New Game (Hard)");
 assert(MenuCaptionWithoutShortcut(u"Save ()")==u"Save ()");
 assert(MenuCaptionWithoutShortcut(L"CONTINUE (ESC)")==L"CONTINUE");
 assert(MenuCaptionWithoutShortcut(L"продолжить (esc)")==L"продолжить");
 using namespace srhd_awa::platform::robot_turn;
 using srhd_awa::platform::controller_profiles::ParseRobotTurnSensitivity;
 assert(ParseRobotTurnSensitivity(u"")==35 && ParseRobotTurnSensitivity(u"45")==45);
 assert(ParseRobotTurnSensitivity(u"0")==10 && ParseRobotTurnSensitivity(u"999")==100 && ParseRobotTurnSensitivity(u"40x")==35);
 namespace profiles=srhd_awa::platform::controller_profiles;
 const auto revision=profiles::revision.load();
 assert(profiles::RobotTurnSensitivity()==35);
 profiles::SetRobotTurnSensitivity(120);
 assert(profiles::RobotTurnSensitivity()==100 && profiles::revision.load()==revision);
 profiles::SetRobotTurnSensitivity(ParseRobotTurnSensitivity(u"broken"));
 assert(profiles::RobotTurnSensitivity()==35);
 assert(profiles::RobotAimSensitivity()==100);
 assert(profiles::ParseRobotAimSensitivity(u"")==100 && profiles::ParseRobotAimSensitivity(u"75")==75);
 assert(profiles::ParseRobotAimSensitivity(u"0")==25 && profiles::ParseRobotAimSensitivity(u"999")==200);
 assert(profiles::ParseRobotAimSensitivity(u"bad")==100);
 profiles::SetRobotAimSensitivity(175);
 assert(profiles::RobotAimSensitivity()==175 && profiles::RobotTurnSensitivity()==35);
 assert(profiles::revision.load()==revision);
 assert(TurnFraction(12000,35)==0 && TurnFraction(-12000,35)==0);
 assert(std::abs(TurnFraction(32767,35)-.35f)<.0001f);
 assert(std::abs(TurnFraction(-32768,35)+.35f)<.0001f);
 assert(TurnFraction(20000,35)>0 && TurnFraction(20000,35)<TurnFraction(30000,35));
}
