"""Route native FRun caller restoration through the real scoped presentation lease."""
def apply(name,text):
 if name!='Robot.cpp':return text
 start=text.index('    std::int32_t FRun(');end=text.index('    void PAS_STDCALL RobotPlaySound(',start);body=text[start:end]
 changes=[
  ('        SavedDirectory = SysUtilsImports::GetCurrentDir();','        SavedDirectory = SysUtilsImports::GetCurrentDir();\n        auto native_caller = srhd_awa::platform::planet_battle::Capture();'),
  ('                        Result = RobotInterface->Run(', '                        if (native_caller) native_caller->EnterBattle();\n                        Result = RobotInterface->Run('),
  ('''                GR_Main::GR_DXReset();
                WindowsSdk::SetWindowTextA(GR_Main::MainWindowHandle, pas::literal_pointer("Rangers"));
                GR_Main::ApplyGammaRamp(GR_Main::DisplayBrightness, GR_Main::DisplayContrast);''', '''                if (native_caller) {
                    native_caller->Restore();
                } else {
                    GR_Main::GR_DXReset();
                    GR_Main::ApplyGammaRamp(GR_Main::DisplayBrightness, GR_Main::DisplayContrast);
                }
                if (!native_caller || !native_caller->UsesNativeWindow())
                    WindowsSdk::SetWindowTextA(GR_Main::MainWindowHandle, pas::literal_pointer("Rangers"));'''),
  ('                if (GR_Main::ShowSystemMouse) {','                if (!native_caller || !native_caller->UsesNativeWindow()) {\n                if (GR_Main::ShowSystemMouse) {'),
  ('                reinterpret_cast<GI_MessageLoop::TMessageLoopGI*>(GlobalsV::RegisteredScreens[GlobalsV::CurrentScreenId])->InvalidateViewport();','                }\n                reinterpret_cast<GI_MessageLoop::TMessageLoopGI*>(GlobalsV::RegisteredScreens[GlobalsV::CurrentScreenId])->InvalidateViewport();')]
 for before,after in changes:
  assert body.count(before)==1,(name,before,body.count(before));body=body.replace(before,after)
 first_progress='                Robot::RobotSetProgress(0.0f);'
 assert body.count(first_progress)==1
 body=body.replace(first_progress,'''#if defined(__SWITCH__)
                battle_loading_percent=-1;
                using namespace srhd_awa::platform::robot_turn;
                sensitivity=DefaultSensitivity;
                if (GR_Main::UserSettingsConfig &&
                    GR_Main::UserSettingsConfig->CountParams(u"RobotTurnSensitivity"_wref.get()))
                    sensitivity=ParseSensitivity(pas::view(GR_Main::UserSettingsConfig->GetParam(u"RobotTurnSensitivity"sv)));
#endif
'''+first_progress)
 updated=text[:start]+body+text[end:]
 progress=updated.index('    void PAS_STDCALL RobotSetProgress(float Fraction) {')
 guard='        if (GR_Main::Direct3DDevice != nullptr) {'
 where=updated.index(guard,progress)
 assert updated[progress:where].count('\n')==2, 'Unexpected RobotSetProgress body'
 portable='''#if defined(__SWITCH__)
        auto* presenter = srhd_awa::platform::renderer_platform::CurrentRgb565Presenter();
        const bool software = GR_Main::Direct3DDevice == nullptr;
        if (software && (!presenter || !GR_Main::ScreenRenderBuffer))
            return;
        if (software) {
            if (!std::isfinite(Fraction)) return;
            Fraction = std::clamp(Fraction, 0.0f, 1.0f);
        }
        using ProgressClock = std::chrono::steady_clock;
        auto& last_percent=battle_loading_percent;
        static thread_local ProgressClock::time_point last_present{};
        const auto now = ProgressClock::now();
        const int percent = software ? int(Fraction * 100.0f + 0.5f) : 0;
        if (software && (percent <= last_percent ||
            (last_percent >= 0 && percent < 100 && now - last_present < std::chrono::milliseconds(120))))
            return;
        if (software && !presenter->PrepareLoadingProgress()) return;
        if (GR_Main::Direct3DDevice != nullptr || presenter) {
#else
        if (GR_Main::Direct3DDevice != nullptr) {
#endif'''
 updated=updated[:where]+portable+updated[where+len(guard):]
 style='''                Panel->SelectBackgroundStyle(3);
                Panel->RefreshBackgroundImages();'''
 assert updated.count(style)==1
 updated=updated.replace(style,'''#if defined(__SWITCH__)
                if (!software || last_percent < 0)
#endif
                {
                    Panel->SelectBackgroundStyle(3);
                    Panel->RefreshBackgroundImages();
                }''')
 end='                Panel->Hide();'
 assert updated[progress:].count(end)==1
 updated=updated[:progress]+updated[progress:].replace(end,end+'''
#if defined(__SWITCH__)
                if (software) {
                    if (percent==100) presenter->CompleteLoadingProgress();
                    last_percent = percent;
                    last_present = now;
                    std::fprintf(stderr, "[MATRIX_LOADING] progress=%d\\n", percent);
                }
#endif''',1)
 return '#include "planet_battle_presentation.hpp"\n#if defined(__SWITCH__)\n#include "rgb565_presentation.hpp"\n#include "robot_turn_sensitivity.hpp"\n#include <algorithm>\n#include <chrono>\n#include <cmath>\n#include <cstdio>\nnamespace { thread_local int battle_loading_percent=-1; }\n#endif\n'+updated
