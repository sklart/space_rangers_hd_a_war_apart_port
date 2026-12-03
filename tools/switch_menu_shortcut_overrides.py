"""Strip display-only PC shortcut hints from the two Rangers menus on Switch."""


def apply(name, text):
    menus = {
        "fMainForm.cpp": ("TfMainForm", "New Load Score Achievements Settings About Exit LoadRobot LoadQuest LoadAB Mods"),
        "fGameMenu.cpp": ("TfGameMenu", "Resume Save Load Settings Help Exit Close Achievements"),
    }
    cls, controls = menus[name]
    entry = f"    void {cls}::OnOpen() {{\n"
    assert text.count(entry) == 1
    names = ", ".join(f'u"{control}"sv' for control in controls.split())
    block = f"""#if defined(__SWITCH__)
        auto* menu = GetByName(u"MainPanel"sv);
        for (auto name : {{{names}}}) {{
            auto* button = pas::class_cast_if<GI_GraphButton::TGraphButtonGI*>(menu->FindByNameRecursive(name));
            if (!button || !button->CaptionLabel) continue;
            const auto caption = button->CaptionLabel->GetText();
            const auto trimmed = srhd_awa::platform::MenuCaptionWithoutShortcut(pas::view(caption));
            if (trimmed.size() != pas::view(caption).size())
                button->SetCaption(pas::WideString(trimmed));
        }}
#endif
"""
    return ('#if defined(__SWITCH__)\n#include "menu_shortcut_suffix.hpp"\n#include "types/GI_Label.hpp"\n#endif\n'
            + text.replace(entry, entry + block, 1))
