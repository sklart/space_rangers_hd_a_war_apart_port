#pragma once
// Included only in the diagnostic host translation unit.
#include "types/ab_MainForm.hpp"
#include "types/GI_Panel.hpp"
#include "types/ab_ShipAI.hpp"
#include "types/ab_Space.hpp"
#include "types/aPath.hpp"
#include "units/ab_Global.hpp"
#include "units/ab_Ship.hpp"
#include "units/ab_Space.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>

namespace e2e515_campaign_arcade {
inline void Observe(const ab_MainForm::TfAB& form) {
    static const bool enabled = std::getenv("E2E515_CAMPAIGN_ARCADE_TRACE") != nullptr;
    if (!enabled) return;
    const auto* current = ab_Space::CurrentArcadeSpace;
    const auto* next = ab_Space::NextArcadeSpace;
    const auto* ship = ab_Ship::PlayerArcadeShip;
    int enemies = 0;
    for (int i = 0; current && i < pas::list_count(current->Objects); ++i) {
        if (pas::class_cast_if<ab_ShipAI::TabShipAI*>(pas::list_at<pas::Object>(current->Objects, i))) ++enemies;
    }
    const std::array<int, 12> state{
        int(ab_Global::ArcadeViewMode), int(ab_Ship::ArcadePaused), int(next != nullptr),
        current ? current->MapPosition.X : 0, current ? current->MapPosition.Y : 0,
        int(current && current == ab_Space::EndArcadeSpace), enemies,
        int(form.VictoryPanel && form.VictoryPanel->Active),
        int(form.DefeatPanel && form.DefeatPanel->Active),
        int(ab_Global::ArcadeAutopilotEnabled), ship ? ship->Health : 0,
        int(form.ShipPath && form.ShipPath->ActiveHead),
    };
    static std::array<int, state.size()> previous{};
    static unsigned sequence = 0;
    if (sequence && state == previous) return;
    previous = state;
    const auto [view, travel_requested, next_site, x, y, destination, site_enemies, victory, defeat,
                autopilot, health, path_active] = state;
    std::fprintf(stderr,
        "E2E515_CAMPAIGN_ARCADE|{\"sequence\":%u,\"view\":%d,\"travel_requested\":%d,\"next_site\":%d,"
        "\"site_x\":%d,\"site_y\":%d,\"destination\":%d,\"site_enemies\":%d,\"victory\":%d,"
        "\"defeat_panel\":%d,\"autopilot\":%d,\"health\":%d,\"path_active\":%d}\n",
        ++sequence, view, travel_requested, next_site, x, y, destination, site_enemies, victory, defeat,
        autopilot, health, path_active);
    std::fflush(stderr);
}
}  // namespace e2e515_campaign_arcade
