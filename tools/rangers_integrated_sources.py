"""Final source transformations specific to the integrated Rangers launcher."""

from e2e516_menu_shortcuts import apply as menu_captions
from e2e516_native_window_overrides import apply as borrowed_window
from e2e516_switch_settings import apply as switch_settings
from e2e515_perf_overrides import apply as instrument


def instrument_integrated_unit(name: str, text: str) -> str:
    # The retained integrated archive uses the ordinary turn worker and the
    # save-ownership implementation. Their standalone watchdog hooks were not
    # linked into the integrated control build.
    if name in {"ThreadCalc.cpp", "aSaveLoad.cpp"}:
        return text
    return instrument(name, text)


def apply(name: str, text: str) -> str:
    if name == "GR_Main.cpp":
        return borrowed_window(text)
    if name == "fCfgSettings.cpp":
        return switch_settings(text)
    if name == "fMainForm.cpp":
        text = menu_captions(name, text)
        original = "pas::view(gameVersionText)"
        alternate = "pas::view(gameVersionText_2)"
        if text.count(original) != 1 or text.count(alternate) != 1:
            raise ValueError("main menu version labels changed")
        for before in (original, alternate):
            text = text.replace(before, f"pas::view(VersionLabel({before}))")
        marker = "namespace fMainForm {"
        if text.count(marker) != 1:
            raise ValueError("main menu namespace changed")
        helper = """namespace fMainForm {
    namespace {
        pas::WideString VersionLabel(std::u16string_view original) {
            const auto version = srhd_awa::platform::product_version;
            if (version.empty()) return pas::WideString(original);
            return pas::concat_wide({original, u" / Switch ", version});
        }
    }
"""
        return '#include "product_version.hpp"\n' + text.replace(marker, helper, 1)
    if name == "fGameMenu.cpp":
        return menu_captions(name, text)
    return text
