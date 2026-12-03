#pragma once
#include "types/LocationClass.hpp"
#include "types/ParameterClass.hpp"
#include "types/ParameterDeltaClass.hpp"
#include "types/PathClass.hpp"
#include "types/TextQuest.hpp"
#include "types/fPlanetQuest.hpp"
#include <cstdio>
#include <cstdlib>

namespace srhd_awa::test {
inline void ObserveQuestChoice(fPlanetQuest::TfPlanetQuest& screen, int row, int id,
                               fPlanetQuest::TQuestChoiceEvent callback) {
    if (!std::getenv("SRHD_TEST_QUEST_PATHS") || !screen.Quest ||
        callback != pas::bind_method<&fPlanetQuest::TfPlanetQuest::ContinueAlongPath>(&screen)) return;
    auto& quest = *screen.Quest;
    auto* path = quest.GetPath(quest.FindPathIndex(id));
    auto* location = quest.GetLocation(quest.FindLocationIndex(path->ToLocationId));
    bool terminal_failure = location->IsDeath || location->IsFailure;
    bool unknown = false;
    for (int i = 1; i <= path->GetParameterChangeCount(); ++i) {
        const auto* change = path->GetParameterChange(i);
        if (change->ParameterIndex <= 0 || change->ParameterIndex > quest.GetParameterCount()) continue;
        const auto* parameter = quest.GetParameter(change->ParameterIndex);
        if (!parameter->Enabled || (parameter->CriticalOutcome != TextQuestInterface::qoDeath &&
            parameter->CriticalOutcome != TextQuestInterface::qoFailure)) continue;
        if (change->UseExpression || change->ChangeByPercent) {
            unknown = true;
            continue;
        }
        const auto value = change->SetValue ? change->ChangeValue :
            static_cast<long long>(parameter->Value) + change->ChangeValue;
        terminal_failure |= parameter->CriticalAtMinimum ?
            value <= parameter->MinValue : value >= parameter->MaxValue;
    }
    std::fprintf(stderr,
        "E2E515_QUEST_PATH|{\"row\":%d,\"from\":%d,\"to\":%d,\"failure\":%s,\"unknown\":%s}\n",
        row, path->FromLocationId, path->ToLocationId,
        terminal_failure ? "true" : "false", unknown ? "true" : "false");
    std::fflush(stderr);
}
}
