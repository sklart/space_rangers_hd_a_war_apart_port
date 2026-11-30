"""Remove the desktop renderer settings from the integrated native Switch UI."""


def wrap(text, start, end):
    assert text.count(start) == 1
    first = text.index(start)
    last = text.index(end, first + len(start))
    return text[:first] + "#if !defined(__SWITCH__)\n" + text[first:last] + "#endif\n" + text[last:]


def apply(text):
    text = wrap(text, '        AddOptionLabel(u"MultiThread"_w,',
                '        AddOptionLabel(u"DefaultOrder"_w,')
    text = wrap(text, '        GlobalsV::MultiThreadEnabled = GetOptionValue(',
                '        GlobalsV::DefaultOrder =')
    text = wrap(text, '        AddOptionLabel(u"VSync"_w,',
                '        AddOptionLabel(u"UseTablesForGov"_w,')
    text = wrap(text, '        if (static_cast<std::uint8_t>(GetOptionValue(u"VSync"sv))',
                '        GR_Main::ShowSystemMouse = GetOptionValue(')
    for count, name in (("Game", "Resolution"), ("Robot", "RobotResolution")):
        first = f"        if (GR_Main::{count}DisplayModeCount == 1) {{\n"
        marker = f'            ValueLabel = AddOptionLabel(u"{name}"_w,'
        assert text.count(first + marker) == 1
        begin = text.index(first) + len(first)
        end = text.index("        } else if", begin)
        text = text[:begin] + "#if !defined(__SWITCH__)\n" + text[begin:end] + "#endif\n" + text[end:]
    start = "        if (Robot::SupportedMultiSampleCount > 1) {\n"
    text = wrap(text, '        AddOptionLabel(u"RobotVSync"_w,', start)
    text = wrap(text, '        Robot::RobotVSync = GetOptionValue(', start)
    end = "        if (static_cast<std::int32_t>(Robot::MaximumAnisotropy) > 0) {\n"
    assert text.count(start) == 2
    marker = start + '            ValueLabel = AddOptionLabel(u"RobotFSAASamples"_w,'
    text = wrap(text, marker, end)
    marker = start + '            Robot::RobotFSAASamples ='
    text = wrap(text, marker, end)
    label='        ValueLabel = AddOptionLabel(u"RobotMaxDistance"_w,'
    assert text.count(label)==1
    text=text.replace(label,'''#if defined(__SWITCH__)
        {
            namespace turn=srhd_awa::platform::robot_turn;
            if (GR_Main::UserSettingsConfig->CountParams(u"RobotTurnSensitivity"_wref.get()))
                turn::sensitivity=turn::ParseSensitivity(pas::view(GR_Main::UserSettingsConfig->GetParam(u"RobotTurnSensitivity"sv)));
            const auto language=pas::view(GR_Main::SelectedLanguage);
            const bool russian=language.starts_with(u"ru") || language.starts_with(u"RU") || language.starts_with(u"Ru");
            ValueLabel=AddOptionLabel(u"RobotTurnSensitivity"_w,
                pas::WideString(russian ? u"Скорость поворота робота"sv : u"Robot turn sensitivity"sv), false);
            AddOptionSlider(ValueLabel, turn::MinimumSensitivity, 100, turn::sensitivity, 5,
                pas::bind_static_method<&TfCfgSettings::FormatInteger>(this));
        }
#endif
'''+label)
    save='        Robot::RobotMaxDistance = GetOptionValue(u"RobotMaxDistance"sv);'
    assert text.count(save)==1
    text=text.replace(save,'''#if defined(__SWITCH__)
        srhd_awa::platform::robot_turn::sensitivity=GetOptionValue(u"RobotTurnSensitivity"sv);
        GR_Main::UserSettingsConfig->SetOrAddParam(u"RobotTurnSensitivity"_wref.get(),
            pas::wide_int_to_str(srhd_awa::platform::robot_turn::sensitivity));
#endif
'''+save)
    return '#if defined(__SWITCH__)\n#include "robot_turn_sensitivity.hpp"\n#endif\n'+text
