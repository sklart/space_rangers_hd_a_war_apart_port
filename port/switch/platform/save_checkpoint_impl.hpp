#pragma once
#include "save_checkpoint.hpp"
#include "types/aGalaxy.hpp"

#if defined(E2E5_HOST_SDL_WINDOW)
#include "save_script_inventory.hpp"
#include "units/EC_Buf.hpp"
#include "units/EC_Expression.hpp"
#include "units/aPlayer.hpp"
#include "units/aItem.hpp"
#include "units/aScript.hpp"
#include "units/fShip2.hpp"
#include "units/System.hpp"
#include "types/aItem.hpp"
#include "types/aPlanet.hpp"
#include "types/aRuins.hpp"
#include "units/Globals.hpp"
#include "units/GlobalsV.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <vector>
#include <stdexcept>
#endif

namespace srhd_awa::platform::e2e515_save_checkpoint {
#if defined(E2E5_HOST_SDL_WINDOW)
struct Hash {
    std::uint64_t value{UINT64_C(14695981039346656037)};
    void Byte(std::uint8_t byte) { value ^= byte; value *= UINT64_C(1099511628211); }
    void Word(std::uint32_t word) { for (unsigned i = 0; i < 4; ++i) Byte(word >> (i * 8)); }
    void Bytes(const void* data, std::int32_t size) {
        if (size < 0 || size > 64 * 1024 * 1024 || (size && !data))
            throw std::runtime_error("invalid save checkpoint buffer");
        Word(size);
        for (int i = 0; i < size; ++i) Byte(static_cast<const std::uint8_t*>(data)[i]);
    }
};
inline std::uint64_t Rng(aGalaxy::TGalaxy* galaxy) {
    std::vector<std::array<std::uint32_t, 3>> rows{{0, 0, galaxy->RandomState}};
    for (int i = 0; i < pas::list_count(galaxy->Stars); ++i) {
        const auto* star = pas::list_at<aGalaxy::TStar>(galaxy->Stars, i);
        rows.push_back({1, star->Id, star->RandomState});
        for (int j = 0; j < pas::list_count(star->Ships); ++j) {
            const auto* ship = pas::list_at<aShip::TShip>(star->Ships, j);
            rows.push_back({3, static_cast<std::uint32_t>(ship->Id), ship->RandomState});
        }
    }
    for (int i = 0; i < pas::list_count(galaxy->Planets); ++i) {
        const auto* planet = pas::list_at<aPlanet::TPlanet>(galaxy->Planets, i);
        rows.push_back({2, planet->Id, planet->RandomState});
    }
    for (int i = 0; i < pas::list_count(galaxy->ShipsInTransit); ++i) {
        const auto* ship = pas::list_at<aShip::TShip>(galaxy->ShipsInTransit, i);
        rows.push_back({3, static_cast<std::uint32_t>(ship->Id), ship->RandomState});
    }
    std::sort(rows.begin(), rows.end());
    Hash hash; hash.Word(rows.size());
    for (const auto& row : rows) for (auto value : row) hash.Word(value);
    return hash.value;
}
inline void Observe(aGalaxy::TGalaxy* galaxy, const char* phase) {
    if (!std::getenv("E2E515_SAVE_CHECKPOINTS")) return;
    auto* player = aPlayer::GetPlayer();
    if (!galaxy || !player) throw std::runtime_error("save checkpoint missing world/player");
    const std::string_view event = phase;
    if (event == "load") if (const auto* selected_quest = std::getenv("E2E515_CAMPAIGN_QUEST")) {
        char* end = nullptr;
        const auto number = std::strtol(selected_quest, &end, 10);
        auto* planet = player->CurrentPlanet;
        if (!planet || !planet->IsCoalitionOwned || end == selected_quest || *end ||
            number < 0 || number >= aGalaxyStruct::FirstLicensedQuestId)
            throw std::runtime_error("campaign quest fixture needs an inhabited coalition planet and a base quest ID");
        auto* destination = planet;
        if (std::getenv("E2E515_QUEST_INTERSTELLAR")) {
            auto* origin = planet->CurrentStar;
            const auto reach = player->GetFuelLimitedJumpRange();
            destination = nullptr;
            int distance = 0;
            for (int i = 0; i < pas::list_count(galaxy->Stars) && !destination; ++i) {
                const auto entry = origin->StarDistances[i];
                auto* star = entry.Star;
                if (!star || star == origin || entry.Distance <= 0 || entry.Distance > reach ||
                    !star->IsConstellationVisible() || star->Constellation->Id == 20 ||
                    star->ShipTypeCounts[aGalaxyStruct::stKling] > 0 || star->Status.Battle ||
                    star->Status.ControlFaction != aGalaxyStruct::sfCoalition || star->Status.CustomFaction != u"")
                    continue;
                for (int j = 0; j < pas::list_count(star->Planets); ++j) {
                    auto* candidate = pas::list_at<aPlanet::TPlanet>(star->Planets, j);
                    if (!candidate->NoLanding && candidate->IsCoalitionOwned &&
                        candidate->GetRelationLevelToShip(player) >= aGalaxyStruct::rlNormal) {
                        destination = candidate;
                        distance = entry.Distance;
                        break;
                    }
                }
            }
            if (!destination) throw std::runtime_error("interstellar quest fixture has no reachable destination");
            std::fprintf(stderr,
                "E2E515_QUEST_PLACEMENT|{\"issuer\":%u,\"origin_star\":%u,\"target\":%u,\"target_star\":%u,\"distance\":%d}\n",
                planet->Id, origin->Id, destination->Id, destination->CurrentStar->Id, distance);
            std::fflush(stderr);
        }
        // Only the copied fixture assigns a known quest resource. The original
        // government still chooses the offer and handles acceptance and payment.
        galaxy->CheckIntegrityChecksum(101);
        destination->TextQuestId = static_cast<std::int32_t>(number);
        GlobalsV::ForcedPlanetQuestId = static_cast<std::int32_t>(number);
        galaxy->PrimeIntegrityChecksum(101);
    }
    if (event == "warehouse-fixture" && std::getenv("E2E515_STORAGE_FIXTURE")) {
        auto* owner = fShip2::TfShip2::GetLocalStorageOwner();
        if (!owner || !fShip2::TfShip2::CanUseLocalStorage()) {
            std::fprintf(stderr, "FAIL HOST storage fixture owner=%d docked=%d ruins=%d\n",
                owner != nullptr, player->IsDockedToShip(), player->RuinsMode);
            throw std::runtime_error("storage fixture needs an accessible warehouse");
        }
        // Two stacks on opposite sides of the warehouse's first visible window.
        galaxy->CheckIntegrityChecksum(101);
        player->AddGoodsToPlayerStorage(aConst::t_Food, 1, 10, owner, 0);
        player->AddGoodsToPlayerStorage(aConst::t_Medicine, 1, 20, owner, 21);
        galaxy->PrimeIntegrityChecksum(101);
        return;
    }
    if (std::getenv("E2E515_HANGAR_SERVICE_FIXTURE") &&
        (event == "load" || event == "hangar-repair" || event == "hangar-refuel")) {
        auto* hull = player->GetHull();
        auto* tank = player->GetFuelTanks();
        if (!hull || hull->Weight < 2 || !tank || tank->Capacity < 2)
            throw std::runtime_error("hangar fixture needs a hull and equipped fuel tank");
        if (event == "load") {
            // Only the copied host fixture is seeded. The game still computes
            // both prices and applies service through the original UI handlers.
            galaxy->CheckIntegrityChecksum(101);
            hull->HullPoints = hull->Weight - std::max(1, hull->Weight / 8);
            tank->Fuel = tank->Capacity / 2;
            player->RefreshDerivedStats(true);
            galaxy->PrimeIntegrityChecksum(101);
        }
        std::fprintf(stderr,
            "E2E515_HANGAR|{\"phase\":\"%s\",\"money\":%d,\"hull\":%d,\"max_hull\":%d,"
            "\"fuel\":%d,\"max_fuel\":%d,\"repair_cost\":%d,\"refuel_cost\":%d}\n",
            phase, player->Money, hull->HullPoints, hull->Weight, tank->Fuel, tank->Capacity,
            aItem::TEquipment_CalculateRepairCost(hull), player->GetFullRefuelCost());
        std::fflush(stderr);
        if (event != "load") return;
    }
    if (event.starts_with("flight-")) {
        static bool scan_fixture_ready = false;
        if (!scan_fixture_ready && event == "flight-orders" && std::getenv("E2E515_SCANNER_FIXTURE")) {
            auto* star = player->CurrentStar;
            const auto offset = std::min<double>(220, player->GetRadarRange() / 2.0);
            if (!star || offset < 60) throw std::runtime_error("scanner fixture needs an active radar and local system");
            for (int i = 0; i < pas::list_count(star->Ships); ++i) {
                auto* ship = pas::list_at<aShip::TShip>(star->Ships, i);
                if (!ship || ship == player || ship->NoScan || !ship->InNormalSpace() ||
                    pas::class_cast_if<aRuins::TRuins*>(ship) || !player->CanResolveObjectWithScanner(ship)) continue;
                const auto previous = ship->Position;
                ship->Position = player->Position;
                ship->Position.X += static_cast<float>(offset);
                star->RefreshSpaceObjectPositions();
                std::fprintf(stderr,
                    "E2E515_SCAN_FIXTURE|{\"id\":%d,\"old_x\":%.1f,\"old_y\":%.1f,\"x\":%.1f,\"y\":%.1f}\n",
                    ship->Id, previous.X, previous.Y, ship->Position.X, ship->Position.Y);
                scan_fixture_ready = true;
                break;
            }
            if (!scan_fixture_ready) throw std::runtime_error("scanner fixture has no eligible local ship");
        }
        auto* target = player->Order == aShip::soJump ? pas::class_cast_if<aGalaxy::TStar*>(player->OrderTarget) : nullptr;
        auto* tank = player->GetFuelTanks();
        std::fprintf(stderr,
            "E2E515_FLIGHT|{\"turn\":%u,\"star\":%u,\"planet\":%u,\"hyperspace\":%s,\"order\":%u,\"target\":%u,\"fuel\":%d}\n",
            static_cast<unsigned>(galaxy->CurrentTurn), player->CurrentStar ? player->CurrentStar->Id : 0u,
            player->CurrentPlanet ? player->CurrentPlanet->Id : 0u, player->InHyperspace ? "true" : "false",
            static_cast<unsigned>(player->Order), target ? target->Id : 0u, tank ? tank->Fuel : -1);
        std::fflush(stderr);
        return;
    }
    const auto rtl_rng = System::RandSeed;
    const auto rng_hash = Rng(galaxy);
    save_object_references::SaveScope save_scope(galaxy);
    auto* buffer = pas::construct_call<EC_Buf::TBufEC>(EC_Buf::TBufEC_Create);
    pas::ScopeExit cleanup = [&]() noexcept { pas::free(buffer); };
    Hash scripts, globals, inventory, ship;
    player->SaveToBuffer(buffer);
    ship.Bytes(buffer->Data, buffer->DataSize);
    scripts.Word(pas::list_count(galaxy->Scripts));
    for (int i = 0; i < pas::list_count(galaxy->Scripts); ++i) {
        buffer->Clear();
        pas::list_at<aScript::TScript>(galaxy->Scripts, i)->SaveState(buffer);
        scripts.Bytes(buffer->Data, buffer->DataSize);
    }
    globals.Word(Globals::SharedScriptVariables->Count);
    for (int i = 0; i < Globals::SharedScriptVariables->Count; ++i) {
        auto* cell = EC_Expression::TVarArrayEC_GetItem(Globals::SharedScriptVariables, i);
        buffer->Clear();
        if (cell->Name == u"GRunStar") {
            const auto binding = save_script_inventory::classify(galaxy, nullptr, cell);
            if (cell->GetDword() && std::string(binding.object_type) != "star")
                throw std::runtime_error("checkpoint GRunStar is not a stable star");
            buffer->AddWideStringZ(cell->Name);
            buffer->AddDWord(cell->GetDword() ? binding.object_id : 0);
        } else cell->SaveToBuffer(buffer);
        globals.Bytes(buffer->Data, buffer->DataSize);
    }
    // Item order is UI state; compare the complete original serialized items
    // as a multiset, retaining IDs, type and duplicates. No object addresses.
    std::vector<std::vector<std::uint8_t>> items;
    for (int i = 0; i < pas::list_count(player->Inventory); ++i) {
        auto* item = pas::list_at<aItem::TItem>(player->Inventory, i);
        buffer->Clear(); buffer->AddIntegerValue(item->ItemType); item->SaveToBuffer(buffer);
        const auto* bytes = static_cast<const std::uint8_t*>(buffer->Data);
        items.emplace_back(bytes, bytes + buffer->DataSize);
    }
    std::sort(items.begin(), items.end());
    inventory.Word(items.size());
    for (const auto& item : items) inventory.Bytes(item.data(), item.size());
    for (int i = 0; i < 8; ++i) {
        const auto& goods = player->CargoGoods[i];
        inventory.Word(goods.Count); inventory.Word(goods.TotalCost);
        inventory.Word(goods.PurchasedCount); inventory.Word(goods.PurchasedTotalCost);
    }
    if (rtl_rng != System::RandSeed || rng_hash != Rng(galaxy))
        throw std::runtime_error("save checkpoint observation changed RNG");
    std::fprintf(stderr,
        "E2E515_CHECKPOINT|{\"phase\":\"%s\",\"turn\":%u,\"money\":%d,\"ship\":%u,\"star\":%u,\"planet\":%u,"
        "\"scripts\":%d,\"generation_seed\":%u,\"galaxy_rng\":%u,\"player_rng\":%u,"
        "\"rng_hash\":\"%016llx\",\"scripts_hash\":\"%016llx\",\"globals_hash\":\"%016llx\","
        "\"inventory_hash\":\"%016llx\",\"inventory_count\":%zu,\"ship_hash\":\"%016llx\"}\n",
        phase, static_cast<unsigned>(galaxy->CurrentTurn), player->Money, player->Id,
        player->CurrentStar ? player->CurrentStar->Id : 0u,
        player->CurrentPlanet ? player->CurrentPlanet->Id : 0u, pas::list_count(galaxy->Scripts),
        galaxy->GenerationSeed, galaxy->RandomState, player->RandomState,
        static_cast<unsigned long long>(rng_hash), static_cast<unsigned long long>(scripts.value),
        static_cast<unsigned long long>(globals.value), static_cast<unsigned long long>(inventory.value), items.size(),
        static_cast<unsigned long long>(ship.value));
    if (std::string_view(phase).starts_with("trade-")) {
        const auto* station = pas::class_cast_if<aRuins::TRuins*>(player->DockedTo);
        if (player->IsOnPlanet() || station) {
            std::fprintf(stderr, "E2E515_TRADE|{\"phase\":\"%s\",\"money\":%d,\"free_space\":%d,\"station\":%u,\"goods\":[",
                phase, player->Money, player->GetCargoFreeSpace(), station ? static_cast<unsigned>(station->Id) : 0u);
            for (int i = 0; i < 8; ++i) {
                const auto& cargo = player->CargoGoods[i];
                std::fprintf(stderr, "%s{\"id\":%d,\"cargo\":%d,\"cost\":%d,\"stock\":%d,\"buy\":%d,\"sell\":%d}",
                    i ? "," : "", i, cargo.Count, cargo.TotalCost, player->GetLocationGoodsEntry(i)->Count,
                    player->ShopGoodsPurchasePrice(i, nullptr), player->ShopGoodsSellPrice(i, nullptr));
            }
            std::fprintf(stderr, "]}\n");
        }
    }
    std::fflush(stderr);
}
#else
inline void Observe(aGalaxy::TGalaxy*, const char*) {}
#endif
} // namespace srhd_awa::platform::e2e515_save_checkpoint
