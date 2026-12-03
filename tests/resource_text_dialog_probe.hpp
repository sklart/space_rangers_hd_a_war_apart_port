#pragma once
#include "types/GI_MessageLoop.hpp"
#include "units/fTextBox.hpp"
#include "stage_log.hpp"
#include <cstdlib>

namespace srhd_awa::test {
inline bool OpenResourceTextProbe(GI_MessageLoop::TObjectGI* control) {
    if (!std::getenv("SRHD_TEST_RESOURCE_TEXT_DIALOG")) return false;
    static pas::WideString value = u"Исходное"_w;
    const auto previous = value;
    const auto answer = fTextBox::ShowTextInputDialog(
        control->MessageLoop, u"Проверка текстового поля"_w, value, 12, 0, 0);
    if (answer == 1 && value == u"Ёж Switch") {
        platform::stage_log::Log("HOST resource text dialog accepted original value");
    } else if (answer == 2 && value == previous) {
        platform::stage_log::Log("HOST resource text dialog cancel left original value");
    } else {
        platform::stage_log::Log("FAIL HOST resource text dialog result");
    }
    return true;
}
}
