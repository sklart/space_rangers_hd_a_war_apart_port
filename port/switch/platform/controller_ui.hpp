#pragma once
#include "controller_focus.hpp"
#include "controller_profile_storage.hpp"
#include "controller_messages.hpp"
#include "stage_log.hpp"
#include "controller_text_entry.hpp"
#include "user_root.hpp"
#include "units/EC_Struct.hpp"
#include "units/GI_MessageBox.hpp"
#include "units/GI_GraphButton.hpp"
#include "units/GI_Label.hpp"
#include "units/GR_Main.hpp"
#include "units/GR_GraphBuf.hpp"
#include "types/fTalk.hpp"
#include "types/fGov.hpp"
#include "types/fGalaxy2.hpp"
#include "types/fStarMap.hpp"
#include "units/aGalaxy.hpp"
#include "units/aPlayer.hpp"
#include "types/aMyFunction.hpp"
#include "types/fRuinsTalk.hpp"
#include "types/fPlanetQuest.hpp"
#include "types/fLoadQuest.hpp"
#include "types/fLoadAB.hpp"
#include "types/GI_PanelScrollBar.hpp"
#include "types/GI_ScrollBar.hpp"
#include "types/fSaveManager.hpp"
#include "types/fCfgSettings.hpp"
#include "types/GI_CountBar.hpp"
#include "types/fGoodsShop2.hpp"
#include "types/fCount2.hpp"
#include "types/aShip.hpp"
#include "types/aRuins.hpp"
#include "types/aPlanet.hpp"
#include "types/SE_Planet.hpp"
#include "types/GI_Image.hpp"
#if defined(E2E5_HOST_SDL_WINDOW)
#include "units/GlobalsV.hpp"
#include "types/aItem.hpp"
#include "types/GI_Window.hpp"
#include "types/fHangar.hpp"
#include "types/fScaner.hpp"
#include "types/ab_MainForm.hpp"
#include "units/aRanger.hpp"
#include "units/ab_Global.hpp"
#include "units/ab_Ship.hpp"
#endif
#include "units/EC_Str.hpp"
#include "units/fShip2.hpp"
#include "units/GI_Zone.hpp"
#if defined(E2E5_HOST_SDL_WINDOW)
#include "save_checkpoint.hpp"
#include "types/BreakMessageGIException.hpp"
#endif
#include "pointer_payload.hpp"
#if !defined(__SWITCH__)
#include "host_atomic_file.hpp"
#endif
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <cstdlib>
#include <sstream>
#include <tuple>
#include <type_traits>
#include <vector>

namespace srhd_awa::platform::controller_ui {
using controller_actions::Action;
using controller_actions::Context;
using controller_messages::Edge;
struct Entry { controller_focus::Node node; GI_MessageLoop::TObjectGI* control; };
using SystemObjectId = std::pair<bool, std::uint32_t>; // planet flag and original object ID
class Scope;
inline thread_local Scope* active{};
inline bool PreferencesFocus(GI_MessageLoop::TMessageLoopGI* loop);
inline GI_Label::TLabelGI* FirstLabel(GI_MessageLoop::TObjectGI* root);
inline void InvalidateFocus(GI_MessageLoop::TMessageLoopGI* loop, std::uint64_t id);
inline thread_local std::uint64_t scope_serial{};

inline bool AllowedContext(Context context) {
  return context != Context::ArcadeGameplay && context != Context::ArcadePause &&
      context != Context::ArcadeResult && context != Context::MatrixRTS &&
      context != Context::MatrixDirectControl && context != Context::SwitchAppletActive &&
      context != Context::SuspendResume && context != Context::ControllerDisconnected;
}
inline fTalk::TfTalkA* DialogChoice(GI_MessageLoop::TObjectGI* object) {
  if (!object || !object->Parent || object->Parent->ControlName != u"TalkPA" ||
      !pas::assigned(object->LeftButtonDownCallback) || !pas::assigned(object->LeftButtonUpCallback) ||
      (!pas::class_cast_if<fTalk::TfTalk*>(object->MessageLoop) &&
       !pas::class_cast_if<fRuinsTalk::TfRuinsTalk*>(object->MessageLoop) &&
       !pas::class_cast_if<fGov::TfGov*>(object->MessageLoop))) return nullptr;
  // Dialog choices store owner-scoped int32 tokens, not pointers.
  // Resolve through the same registry as their original choice-up handlers.
  if (object->UserValue >= 0 || object->UserValue < INT32_MIN) return nullptr;
  try {
    return pointer_payload::Resolve<fTalk::TfTalkA*>(object->MessageLoop,
                                                       static_cast<std::int32_t>(object->UserValue));
  } catch (const std::runtime_error&) {
    return nullptr;
  }
}
inline bool PlanetQuestChoice(GI_MessageLoop::TObjectGI* object) {
  // AddChoice stores its transaction in UserValue. Disabled rows have no
  // transaction but still install a down/up pair for their pointer visuals.
  return object->Parent && object->Parent->ControlName == u"ActionListWindow" &&
      pas::class_cast_if<fPlanetQuest::TfPlanetQuest*>(object->MessageLoop) && object->UserValue &&
      pas::assigned(object->LeftButtonDownCallback) && pas::assigned(object->LeftButtonUpCallback);
}
inline GI_MessageLoop::TObjectGI* SaveSlotRow(GI_MessageLoop::TObjectGI* object) {
  if (!object) return nullptr;
  auto* row = pas::class_cast_if<GI_Edit::TEditGI*>(object) ? object->Parent : object;
  if (!row || !row->Parent || row->Parent->ControlName != u"PanelSlot" ||
      !pas::assigned(row->LeftButtonDownCallback) ||
      !pas::class_cast_if<fSaveManager::TfSaveManager*>(row->MessageLoop)) return nullptr;
  return row;
}
inline fLoadQuest::TfLoadQuest* QuestSelectorRow(GI_MessageLoop::TObjectGI* object) {
  if (!object || !object->Parent || object->Parent->ControlName != u"PanelSlot" ||
      !pas::assigned(object->LeftButtonDownCallback) || object->UserValue < 0) return nullptr;
  auto* selector = pas::class_cast_if<fLoadQuest::TfLoadQuest*>(object->MessageLoop);
  return selector && object->UserValue < selector->Entries.length() ? selector : nullptr;
}
inline bool QuestEntryUnlocked(fLoadQuest::TfLoadQuest* selector, GI_MessageLoop::TObjectGI* row) {
  return selector->Entries[static_cast<std::int32_t>(row->UserValue)].RequiredAccess <= selector->AccessLevel;
}
inline fLoadAB::TfLoadAB* ArcadeSelectorRow(GI_MessageLoop::TObjectGI* object) {
  if (!object || !object->Parent || object->Parent->ControlName != u"PanelSlot" ||
      !pas::assigned(object->LeftButtonDownCallback) || object->UserValue < 0) return nullptr;
  auto* selector = pas::class_cast_if<fLoadAB::TfLoadAB*>(object->MessageLoop);
  return selector && object->UserValue < selector->Entries.length() ? selector : nullptr;
}
inline bool VisibleWithinList(GI_MessageLoop::TObjectGI* object, WindowsSdk::TPoint center) {
  if (pas::class_cast_if<fCfgSettings::TfCfgSettings*>(object->MessageLoop)) {
    for (auto* parent = object->Parent; parent; parent = parent->Parent) {
      if (parent->ControlName == u"PanelSet" &&
          pas::class_cast_if<GI_PanelScrollBar::TPanelScrollBarGI*>(parent))
        return parent->ContainsPoint(center);
    }
  }
  if (PlanetQuestChoice(object) || QuestSelectorRow(object) || ArcadeSelectorRow(object))
    return object->Parent->ContainsPoint(center);
  if (const auto* row = SaveSlotRow(object)) return row->Parent->ContainsPoint(center);
  return true;
}
inline fGoodsShop2::TfGoodsShop2* GoodsRow(GI_MessageLoop::TObjectGI* object) {
  if (!object) return nullptr;
  auto* shop = pas::class_cast_if<fGoodsShop2::TfGoodsShop2*>(object->MessageLoop);
  auto* button = pas::class_cast_if<GI_GraphButton::TGraphButtonGI*>(object);
  if (!shop || !button || button->Disabled || pas::assigned(button->DownCallback) ||
      pas::assigned(button->UpCallback) || button->OnPressCode) return nullptr;
  const auto name = static_cast<std::u16string_view>(object->ControlName);
  if (name.size() < 4 || name.substr(0, 3) != u"Tov") return nullptr;
  const bool market = name.size() == 4 && name[3] >= u'0' && name[3] <= u'7';
  const bool cargo = name.size() == 5 && name[3] == u'1' && name[4] >= u'0' && name[4] <= u'7';
  return market || cargo ? shop : nullptr;
}
inline GI_CountBar::TCountBarGI* SettingsSlider(GI_MessageLoop::TObjectGI* object) {
  auto* slider = pas::class_cast_if<GI_CountBar::TCountBarGI*>(object);
  if (!slider || slider->Minimum >= slider->Maximum || !pas::assigned(slider->PositionChangedCallback) ||
      !pas::class_cast_if<fCfgSettings::TfCfgSettings*>(object->MessageLoop)) return nullptr;
  return slider;
}
inline const GI_MessageLoop::TObjectMouseEventGI* ShipInventoryAction(GI_MessageLoop::TObjectGI* object) {
  auto* ship = pas::class_cast_if<fShip2::TfShip2*>(object->MessageLoop);
  if (!ship) return nullptr;
  const bool carrying = ship->SelectedHoldKind != fShip2::phkEmpty;
  const auto name = pas::view(object->ControlName);
  if (auto* zone = pas::class_cast_if<GI_Zone::TZoneGI*>(object)) {
    if (name == u"S_Hull_0z" && carrying && pas::assigned(zone->ZoneMouseUpCallback))
      return &zone->ZoneMouseUpCallback;
    if (!pas::assigned(zone->ZoneMouseDownCallback)) return nullptr;
    if (name.starts_with(u"Art") && name.ends_with(u"z")) return &zone->ZoneMouseDownCallback;
    if (name.size() == 4 && name.starts_with(u"S_") && name[2] >= u'0' && name[2] <= u'5' && name[3] == u'z') {
      const auto index = ship->HoldFirstIndex + (name[2] - u'0');
      auto* entries = fShip2::PlayerHoldEntries;
      if (carrying || (entries && index >= 0 && index < pas::list_count(entries) &&
          pas::list_at<fShip2::TPlayerHoldUnit>(entries, index)->Kind != fShip2::phkEmpty))
        return &zone->ZoneMouseDownCallback;
    } else if (name.starts_with(u"S_") && name.ends_with(u"z") && fShip2::PlayerHoldShip) {
      if (carrying || fShip2::PlayerHoldShip->FindEquippedItemInSlot(
                          fShip2::TfShip2::SlotToTip(name), EC_Str::ExtractDigitsToIntW(name)))
        return &zone->ZoneMouseDownCallback;
    }
  } else if (auto* image = pas::class_cast_if<GI_Image::TImageGI*>(object)) {
    if (name.starts_with(u"RHItem") && pas::assigned(image->LeftButtonDownCallback) &&
        (carrying || !pas::view(image->ImagePath).empty())) return &image->LeftButtonDownCallback;
    if (name.starts_with(u"Storage_") && pas::assigned(image->LeftButtonUpCallback) &&
        (carrying || !pas::view(image->ImagePath).empty())) return &image->LeftButtonUpCallback;
  }
  return nullptr;
}
inline bool Callable(GI_MessageLoop::TObjectGI* object) {
  if (auto* selector = QuestSelectorRow(object)) return QuestEntryUnlocked(selector, object);
  if (PlanetQuestChoice(object) || SettingsSlider(object)) return true;
  if (const auto* choice = DialogChoice(object))
    return pas::assigned(choice->Callback) || pas::assigned(choice->FallbackCallback);
  if (pas::class_cast_if<GI_Edit::TEditGI*>(object)) return true;
  // This slider needs move/up delivery; a one-shot native Confirm cannot own
  // its drag. Keep it in the cursor adapter instead of starting a stuck drag.
  if (object->ControlName == u"PanelBar" && pas::class_cast_if<fCount2::TfCount2*>(object->MessageLoop)) return false;
  if (GoodsRow(object)) return true;
  if (ShipInventoryAction(object)) return true;
  if (pas::view(object->ControlName).starts_with(u"RHItem") &&
      pas::class_cast_if<fShip2::TfShip2*>(object->MessageLoop)) return false;
  if (auto* button = pas::class_cast_if<GI_GraphButton::TGraphButtonGI*>(object)) {
    if (button->Disabled && (button->Kind == GI_GraphButton::gbkDisable || button->Kind == GI_GraphButton::gbkFixDisable)) return false;
    // Dual-edge hold controls retain the cursor fallback until their complete
    // hold/release contract is mapped. Single-action buttons are direct calls.
    if ((button->Kind == GI_GraphButton::gbkNormal || button->Kind == GI_GraphButton::gbkDisable) &&
        pas::assigned(button->DownCallback) && pas::assigned(button->UpCallback)) return false;
    return pas::assigned(button->UpCallback) || pas::assigned(button->DownCallback) || button->OnPressCode;
  }
  return pas::assigned(object->LeftButtonDownCallback) && !pas::assigned(object->LeftButtonUpCallback);
}
inline void Collect(GI_MessageLoop::TObjectGI* object, GI_MessageLoop::TMessageLoopGI* loop,
                    std::vector<Entry>& entries) {
  if (!object || !object->Active || object->HitTestDisabled) return;
  const auto box = object->HitTestBounds;
  const auto width = std::int64_t(box.Right) - box.Left, height = std::int64_t(box.Bottom) - box.Top;
  const WindowsSdk::TPoint center{static_cast<std::int32_t>(std::int64_t(box.Left) + width / 2),
                                static_cast<std::int32_t>(std::int64_t(box.Top) + height / 2)};
  if (object != loop->ContentPanel && object != loop->RootUiObject &&
      width > 0 && height > 0 && width <= INT32_MAX && height <= INT32_MAX && Callable(object) &&
      center.X >= loop->ViewportRect.Left && center.X < loop->ViewportRect.Right &&
      center.Y >= loop->ViewportRect.Top && center.Y < loop->ViewportRect.Bottom &&
      VisibleWithinList(object, center) && !object->IsOccludedAtPoint(center))
    entries.push_back({{static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(object)),
                       box.Left, box.Top, box.Right - box.Left, box.Bottom - box.Top, true}, object});
  for (auto* child = object->FirstChild; child; child = child->NextSibling) Collect(child, loop, entries);
}

class Scope {
public:
  explicit Scope(GI_MessageLoop::TMessageLoopGI* owner) : owner(owner), previous(active) {
    controller_profile_storage::Load(); active = this;
    focus = controller_profiles::Get().profile == controller_profiles::Profile::Hybrid;
    input_platform::SetUiFocusPolicy(false, focus);
  }
  ~Scope() {
    active = previous;
    if (previous) previous->trace_snapshot.clear();
    input_platform::SetUiFocusPolicy(previous && previous->available, previous && previous->focus);
  }
  Scope(const Scope&) = delete;
  Scope& operator=(const Scope&) = delete;
  GI_MessageLoop::TMessageLoopGI* owner;
  Scope* previous;
  std::vector<Entry> entries;
  std::vector<controller_focus::Node> graph;
  std::uint64_t selected{}, profile_revision{};
  const std::uint64_t serial{++scope_serial};
  std::string trace_snapshot;
  std::optional<WindowsSdk::TPoint> ship_inspection;
  std::optional<SystemObjectId> system_target;
  std::optional<WindowsSdk::TRect> painted_focus;
  bool focus{}, available{}, quest_answer_initialized{};
};

inline WindowsSdk::TPoint ShipItemInfoPoint(fShip2::TfShip2* ship) {
  if (active && active->owner == ship && active->ship_inspection) return *active->ship_inspection;
  return ship->GetCursorPoint();
}

inline void CloseShipInspection(Scope& state) {
  if (!state.ship_inspection) return;
  state.ship_inspection.reset();
  static_cast<fShip2::TfShip2*>(state.owner)->HideItemInfo(nullptr, 0);
}

// Opt-in host instrumentation publishes immutable snapshots on the UI thread.
// The pad driver can match visible quest labels without dereferencing game controls.
inline void TraceGraph(Scope& state) {
#ifndef __SWITCH__
  static const bool enabled = std::getenv("E2E515_FOCUS_TRACE") != nullptr;
  if (!enabled) return;
  static const bool trace_quest_text = std::getenv("E2E515_QUEST_TRACE") != nullptr;
  std::ostringstream snapshot;
  const auto utf16 = [&](std::u16string_view text) {
    constexpr char hex[] = "0123456789abcdef";
    for (const auto unit : text.substr(0, 4096))
      snapshot << hex[(unit >> 12) & 15] << hex[(unit >> 8) & 15] << hex[(unit >> 4) & 15] << hex[unit & 15];
    snapshot << '\n';
  };
  snapshot << "controller graph scope=" << state.serial << " selected=" << state.selected
           << " count=" << state.entries.size();
#if defined(E2E5_HOST_SDL_WINDOW)
  if (std::getenv("SRHD_HOSTVIEW_FOCUS")) snapshot << " screen=" << static_cast<unsigned>(GlobalsV::CurrentScreenId);
#endif
  snapshot << '\n';
  if (trace_quest_text) if (auto* quest = pas::class_cast_if<fPlanetQuest::TfPlanetQuest*>(state.owner)) {
    snapshot << "quest page utf16=";
    utf16(pas::view(quest->CurrentText));
  }
#if defined(E2E5_HOST_SDL_WINDOW)
  if (const auto* selected_quest = std::getenv("E2E515_CAMPAIGN_QUEST")) {
    if (const auto* player = aPlayer::GetPlayer(); player && player->CurrentPlanet) {
      const auto number = std::atoi(selected_quest);
      const aRanger::TQuest* active_quest = nullptr;
      for (int i = 0; i < pas::list_count(player->Quests); ++i) {
        const auto* quest = pas::list_at<aRanger::TQuest>(player->Quests, i);
        if (quest->QuestType == aGalaxyStruct::qtPlanetQuest && quest->QuestNumber == number) {
          active_quest = quest;
          break;
        }
      }
      unsigned completed = 0;
      for (int i = 0; i < pas::list_count(aRanger::PlayerOldQuests); ++i) {
        const auto* quest = pas::list_at<aRanger::TPlayerOldQuest>(aRanger::PlayerOldQuests, i);
        if (quest->QuestType == aGalaxyStruct::qtPlanetQuest && quest->QuestNumber == number && quest->Successful)
          ++completed;
      }
      const auto* target = active_quest ? pas::class_cast_if<aPlanet::TPlanet*>(active_quest->ObjectiveTarget) : nullptr;
      snapshot << "campaign quest planet=" << player->CurrentPlanet->Id << " money=" << player->Money
               << " active=" << bool(active_quest) << " successful=" << bool(active_quest && active_quest->Successful)
               << " reward=" << (active_quest ? active_quest->RewardMoney : 0)
               << " issuer=" << (active_quest && active_quest->Planet ? active_quest->Planet->Id : 0)
               << " target=" << (target ? target->Id : 0) << " completed=" << completed << '\n';
    }
  }
  static const bool trace_arcade_weapons = std::getenv("E2E515_ARCADE_WEAPON_TRACE") != nullptr;
  if (std::getenv("E2E515_ARCADE_TRACE")) {
    if (auto* arcade = pas::class_cast_if<ab_MainForm::TfAB*>(state.owner)) {
      snapshot << "arcade state view=" << static_cast<unsigned>(ab_Global::ArcadeViewMode)
               << " autopilot=" << static_cast<unsigned>(ab_Global::ArcadeAutopilotEnabled)
               << " paused=" << static_cast<unsigned>(arcade->SimulationPaused)
               << " ticks=" << ab_Global::ArcadeTickCount / 8 * 8 << '\n';
      if (const auto* ship = ab_Ship::PlayerArcadeShip; trace_arcade_weapons && ship) {
        snapshot << "arcade weapons primary=" << ship->PrimaryWeapon << " secondary=" << ship->SecondaryWeapon
                 << " primary_tick=" << ship->LastPrimaryFireTick << " secondary_tick=" << ship->LastSecondaryFireTick
                 << " turning=" << (ship->TurnInput != 0)
                 << " moving=" << (ship->Velocity.X != 0 || ship->Velocity.Y != 0) << '\n';
      }
    }
    if (auto* selector = pas::class_cast_if<fLoadAB::TfLoadAB*>(state.owner)) {
      snapshot << "arcade selector category=" << selector->Category << " selected=" << selector->SelectedIndex
               << " entries=" << selector->Entries.length() << '\n';
    }
  }
  if (std::getenv("E2E515_SYSTEM_CAMERA_TRACE")) if (auto* map = pas::class_cast_if<fStarMap::TfStarMap*>(state.owner)) {
    auto* player = aPlayer::GetPlayer();
    if (player && map->Mode == fStarMap::smmOrders) {
      const auto center = map->GetMapCenter();
      snapshot << "system camera x=" << center.X << " y=" << center.Y
               << " ship_x=" << static_cast<int>(player->Position.X)
               << " ship_y=" << static_cast<int>(player->Position.Y)
               << " order=" << static_cast<unsigned>(player->Order)
               << " focus=" << input_platform::UiFocusMode() << '\n';
    }
  }
  if (std::getenv("E2E515_SYSTEM_TARGET_TRACE")) if (auto* map = pas::class_cast_if<fStarMap::TfStarMap*>(state.owner)) {
    if (auto* player = aPlayer::GetPlayer(); player && map->Mode == fStarMap::smmOrders) {
      const auto* ship = pas::class_cast_if<aShip::TShip*>(map->DisplayedObject);
      const auto* planet = pas::class_cast_if<aPlanet::TPlanet*>(map->DisplayedObject);
      const auto* landing = player->Order == aShip::soLand ?
          pas::class_cast_if<aPlanet::TPlanet*>(player->OrderTarget) : nullptr;
      snapshot << "system target kind=" << (ship ? 1 : planet ? 2 : 0)
               << " id=" << (ship ? static_cast<std::uint32_t>(ship->Id) : planet ? planet->Id : 0)
               << " player=" << static_cast<std::uint32_t>(player->Id)
               << " order=" << static_cast<unsigned>(player->Order)
               << " landing=" << (landing ? landing->Id : 0)
               << " selected=" << state.system_target.has_value() << '\n';
    }
  }
  if (std::getenv("E2E515_SYSTEM_DOCK_TRACE")) if (auto* player = aPlayer::GetPlayer()) {
    const auto* target = player->Order == aShip::soLand ?
        pas::class_cast_if<aShip::TShip*>(player->OrderTarget) : nullptr;
    snapshot << "system docking current=" << (player->DockedTo ? player->DockedTo->Id : 0)
             << " target=" << (target ? target->Id : 0) << '\n';
  }
  if (std::getenv("E2E515_SYSTEM_SCAN_TRACE")) {
    if (const auto* map = pas::class_cast_if<fStarMap::TfStarMap*>(state.owner))
      snapshot << "system scanner armed=" << static_cast<unsigned>(map->ScannerSelectionActive) << '\n';
    if (const auto* scanner = pas::class_cast_if<fScaner::TfScaner*>(state.owner); scanner && scanner->ShipToInspect)
      snapshot << "system scanner result=" << scanner->ShipToInspect->Id << '\n';
  }
  static const bool trace_inventory = std::getenv("E2E515_INVENTORY_TRACE") != nullptr;
  if (trace_inventory) if (auto* ship = pas::class_cast_if<fShip2::TfShip2*>(state.owner)) {
    const auto kind = ship->SelectedHoldKind;
    const auto* item = (kind == fShip2::phkEquipment || kind == fShip2::phkArtefact) ? ship->SelectedHoldItem : nullptr;
    snapshot << "ship inventory held_kind=" << static_cast<unsigned>(kind)
             << " held_item=" << (item ? static_cast<std::uint32_t>(item->Id) : 0) << '\n';
    snapshot << "ship cargo first=" << ship->HoldFirstIndex << '\n';
    if (std::getenv("E2E515_STORAGE_FIXTURE") && fShip2::PlayerHoldShip) {
      const auto quantity = kind == fShip2::phkGoods && ship->SelectedGoodsIndex == aConst::t_Medicine ?
          ship->SelectedGoodsQuantity : 0;
      snapshot << "ship storage first=" << ship->StorageFirstSlot << " held_medicine=" << quantity
               << " cargo_medicine=" << fShip2::PlayerHoldShip->CargoGoods[aConst::t_Medicine].Count << '\n';
    }
    const bool item_info = ship->ItemInfoWindow && ship->ItemInfoWindow->Active && ship->DisplayedItemKey &&
        ship->ItemNameLabel && !pas::view(ship->ItemNameLabel->GetText()).empty();
    snapshot << "ship item info visible=" << item_info
             << " requested=" << state.ship_inspection.has_value()
             << " key=" << (item_info ? static_cast<std::uint32_t>(ship->DisplayedItemKey) : 0) << '\n';
  }
#endif
  for (const auto& entry : state.entries) {
    std::string name;
    for (auto c : static_cast<std::u16string_view>(entry.control->ControlName)) {
      if (name.size() >= 64) break;
      name += c >= '!' && c <= '~' ? static_cast<char>(c) : '_';
    }
    if (name.empty() && DialogChoice(entry.control)) name = "DialogChoice" + std::to_string(entry.node.y);
    if (name.empty() && ArcadeSelectorRow(entry.control)) name = "Arena" + std::to_string(entry.control->UserValue);
    snapshot << "controller node scope=" << state.serial << " id=" << entry.node.id
             << " box=" << entry.node.x << ',' << entry.node.y << ',' << entry.node.width << ',' << entry.node.height
             << " name=" << name << '\n';
    if (trace_quest_text && PlanetQuestChoice(entry.control)) {
      if (auto* label = FirstLabel(entry.control)) {
        const auto text = label->GetText();
        snapshot << "quest answer id=" << entry.node.id << " utf16=";
        utf16(pas::view(text));
      }
    }
    if (trace_quest_text) if (auto* government = pas::class_cast_if<fGov::TfGov*>(state.owner)) {
      if (const auto* row = DialogChoice(entry.control)) {
        const char* action = nullptr;
        if (row->Callback == pas::bind_method<&fGov::TfGov::RequestQuest>(government)) action = "request";
        else if (row->Callback == pas::bind_method<&fGov::TfGov::AcceptQuest>(government)) action = "accept";
        else if (row->Callback == pas::bind_method<&fGov::TfGov::ReturnToPlanet>(government)) action = "return";
        if (action) snapshot << "government action id=" << entry.node.id << " name=" << action << '\n';
      }
    }
  }
  const auto text = snapshot.str();
  static std::uint64_t last_published_scope{};
  if (text == state.trace_snapshot && last_published_scope == state.serial) return;
  char done[96]{};
  std::snprintf(done, sizeof(done), "controller graph ready scope=%llu", static_cast<unsigned long long>(state.serial));
  if (const auto* path = std::getenv("E2E515_FOCUS_SNAPSHOT")) {
    const auto temporary = std::string(path) + ".tmp";
    {
      std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
      file << text << done << '\n'; file.flush();
      if (!file) { stage_log::Log("FAIL HOST focus snapshot write"); return; }
    }
    if (!host_atomic_file::Publish(temporary, path, std::chrono::milliseconds(100))) {
      stage_log::Log("FAIL HOST focus snapshot publish");
      return;
    }
    // The control protocol reads a single atomic snapshot, never a partially
    // appended log record. Keep only its summary in the human-readable journal.
    stage_log::Log(text.substr(0, text.find('\n')).c_str());
    stage_log::Log(done);
    state.trace_snapshot = text;
    last_published_scope = state.serial;
    return;
  }
  state.trace_snapshot = text;
  last_published_scope = state.serial;
  std::istringstream lines(text);
  for (std::string line; std::getline(lines, line);) stage_log::Log(line.c_str());
  stage_log::Log(done);
#endif
}

inline WindowsSdk::TRect FocusDamage(const controller_focus::Node& node) {
  return {node.x - 3, node.y - 3, node.x + node.width + 3, node.y + node.height + 3};
}

inline void Refresh(GI_MessageLoop::TMessageLoopGI* loop) {
  if (!active || active->owner != loop) return;
  auto& state = *active;
  const bool quest = pas::class_cast_if<fPlanetQuest::TfPlanetQuest*>(loop);
  const auto revision = controller_profiles::revision.load();
  if (revision != state.profile_revision) {
    state.focus = controller_profiles::Get().profile == controller_profiles::Profile::Hybrid;
    state.profile_revision = revision;
  }
  // Recovery controls must remain directly usable even in the Cursor profile.
  if (PreferencesFocus(loop)) state.focus = true;
  state.entries.clear(); state.graph.clear();
  if (AllowedContext(input_platform::GetInputContext())) Collect(loop->ContentPanel ? loop->ContentPanel : loop->RootUiObject, loop, state.entries);
  for (const auto& entry : state.entries) state.graph.push_back(entry.node);
  const auto previous_selection = state.selected;
  const auto* selection = controller_focus::Find(state.graph, previous_selection);
  if (!selection || (quest && !state.quest_answer_initialized)) {
    if (!selection) state.selected = controller_focus::First(state.graph);
    if (quest) {
      const Entry* first_answer = nullptr;
      for (const auto& entry : state.entries)
        if (PlanetQuestChoice(entry.control) && (!first_answer || entry.node.y < first_answer->node.y))
          first_answer = &entry;
      if (first_answer) {
        state.selected = first_answer->node.id;
        state.quest_answer_initialized = true;
      }
    }
    if (input_platform::GetInputContext() == Context::MainMenu)
      for (const auto& entry : state.entries) if (entry.control->ControlName == u"New") { state.selected = entry.node.id; break; }
    if (pas::class_cast_if<fCount2::TfCount2*>(loop))
      for (const auto& entry : state.entries) if (entry.control->ControlName == u"Ok") { state.selected = entry.node.id; break; }
  }
  const bool selection_changed = state.selected != previous_selection;
  if (selection_changed) selection = controller_focus::Find(state.graph, state.selected);
  const bool visible = selection && !state.system_target && input_platform::UiFocusMode();
  const auto damage = visible ? FocusDamage(*selection) : WindowsSdk::TRect{};
  bool repaint = selection_changed;
  if (const auto& previous = state.painted_focus; previous &&
      (!visible || previous->Left != damage.Left || previous->Top != damage.Top ||
       previous->Right != damage.Right || previous->Bottom != damage.Bottom)) {
    // The control may have moved or been destroyed since the last draw.
    loop->QueueUpdateRect(*previous);
    state.painted_focus.reset();
    repaint = true;
  }
  if (visible && repaint) loop->QueueUpdateRect(damage);
  state.available = !state.entries.empty() || (quest && AllowedContext(input_platform::GetInputContext()));
  input_platform::SetUiFocusPolicy(state.available, state.focus);
  TraceGraph(state);
}
inline void InvalidateFocus(GI_MessageLoop::TMessageLoopGI* loop, std::uint64_t id) {
  if (!active) return;
  if (const auto* node = controller_focus::Find(active->graph, id))
    loop->QueueUpdateRect(FocusDamage(*node));
}
inline void Activate(GI_MessageLoop::TObjectGI* object) {
  if (const auto* action = ShipInventoryAction(object)) {
    const auto& box = object->HitTestBounds;
    const WindowsSdk::TPoint point{box.Left + (box.Right - box.Left) / 2, box.Top + (box.Bottom - box.Top) / 2};
    // The original transaction can rebuild the inventory or open a modal window.
    const auto callback = *action;
    callback(object, 0, point);
    return;
  }
  if (auto* shop = GoodsRow(object)) {
    if (!shop->CursorControl) return;
    const auto& box = object->HitTestBounds;
    const WindowsSdk::TPoint point{box.Left + (box.Right - box.Left) / 2, box.Top + (box.Bottom - box.Top) / 2};
    auto* cursor = shop->CursorControl;
    const auto previous = cursor->LocalPosition;
    pas::ScopeExit restore = [cursor, previous]() noexcept { cursor->SetPosition(previous); };
#if defined(E2E5_HOST_SDL_WINDOW)
    save_checkpoint::ObserveCurrentWorld("trade-quantity-before");
#endif
    // The original handler uses GetCursorPoint as well as its Point argument.
    // Its stock, money/cargo limits, quantity dialog and transaction stay intact.
    cursor->SetPosition(point);
    try {
      shop->GoodsMouseUp(shop->GetByName(u"MainPanel"sv), 0, point);
    } catch (...) {
#if defined(E2E5_HOST_SDL_WINDOW)
      // Original mouse handlers finish with this control-flow exception.
      if (pas::class_cast_if<BreakMessageGIException::EBreakMessageGI*>(pas::caught_object()))
        save_checkpoint::ObserveCurrentWorld("trade-quantity-after");
#endif
      throw; // Keep the original message-loop exception boundary.
    }
#if defined(E2E5_HOST_SDL_WINDOW)
    save_checkpoint::ObserveCurrentWorld("trade-quantity-after");
#endif
    return;
  }
  if (PlanetQuestChoice(object) || DialogChoice(object)) {
    const auto& box = object->HitTestBounds;
    const WindowsSdk::TPoint point{box.Left + (box.Right - box.Left) / 2, box.Top + (box.Bottom - box.Top) / 2};
    // These two audited handlers are visual press then the original choice
    // transaction. The up handler may rebuild/free the row; do not touch it again.
    object->LeftButtonDownCallback(object, 0, point);
    object->LeftButtonUpCallback(object, 0, point);
    return;
  }
  if (auto* edit = pas::class_cast_if<GI_Edit::TEditGI*>(object)) {
    if (edit->MessageLoop) {
      // Mouse input selects the save-slot parent before entering its edit.
      // Keep that original transaction when semantic focus activates the edit.
      auto* parent = edit->Parent;
      auto* save = pas::class_cast_if<fSaveManager::TfSaveManager*>(edit->MessageLoop);
      if (save && parent && save->SelectedSlot != parent->UserValue &&
          parent->Parent && parent->Parent->ControlName == u"PanelSlot" &&
          pas::assigned(parent->LeftButtonDownCallback)) {
        const auto& box = edit->HitTestBounds;
        parent->LeftButtonDownCallback(parent, 0,
            {box.Left + (box.Right - box.Left) / 2, box.Top + (box.Bottom - box.Top) / 2});
      }
      edit->MessageLoop->SetFocusedControl(edit);
    }
    controller_text_entry::Open(edit);
    return;
  }
  if (auto* button = pas::class_cast_if<GI_GraphButton::TGraphButtonGI*>(object)) {
#if defined(E2E5_HOST_SDL_WINDOW)
    const char* service = nullptr;
    if (pas::class_cast_if<fHangar::TfHangar*>(object->MessageLoop)) {
      if (std::getenv("E2E515_STORAGE_FIXTURE") && object->ControlName == u"PM_Ship")
        save_checkpoint::ObserveCurrentWorld("warehouse-fixture");
      if (std::getenv("E2E515_HANGAR_SERVICE_FIXTURE")) {
        if (object->ControlName == u"ButRepair") service = "hangar-repair";
        if (object->ControlName == u"ButRefuel") service = "hangar-refuel";
      }
    }
#endif
    if (button->Kind == GI_GraphButton::gbkFix || button->Kind == GI_GraphButton::gbkFixDisable) {
      button->Down = !button->Down;
      button->UpdateStateVisuals();
      if (button->Down && pas::assigned(button->DownCallback)) button->DownCallback(button);
      else if (!button->Down && pas::assigned(button->UpCallback)) button->UpCallback(button);
    } else if (pas::assigned(button->UpCallback)) button->UpCallback(button);
    else if (pas::assigned(button->DownCallback)) button->DownCallback(button);
    button->ExecuteOnPressCode();
#if defined(E2E5_HOST_SDL_WINDOW)
    if (service) save_checkpoint::ObserveCurrentWorld(service);
#endif
    return;
  }
  if (pas::assigned(object->LeftButtonDownCallback)) {
    const auto& box = object->HitTestBounds;
    object->LeftButtonDownCallback(object, 0, {box.Left + (box.Right - box.Left) / 2, box.Top + (box.Bottom - box.Top) / 2});
  }
}

struct Preferences { bool active{}; unsigned row{}; controller_profiles::Settings pending; };
inline thread_local Preferences preferences;
inline bool PreferencesFocus(GI_MessageLoop::TMessageLoopGI* loop) {
  return preferences.active && pas::class_cast_if<GI_MessageBox::TMessageBoxGI*>(loop);
}
inline std::u16string Number(int value) { const auto str = std::to_string(value); return {str.begin(), str.end()}; }
inline pas::WideString Summary() {
  const auto& p = preferences.pending;
  const std::u16string yes = u"Вкл", no = u"Выкл";
  std::u16string text = u"Контроллер: D-pad выбирает/изменяет\n";
  text += controller_profiles::Get().swap_confirm_cancel ? u"B: сохранить; A: отмена; X: сброс\n\n" : u"A: сохранить; B: отмена; X: сброс\n\n";
  const std::u16string rows[]{std::u16string(u"Профиль: ") + (p.profile == controller_profiles::Profile::Hybrid ? u"Гибридный" : u"Курсорный"),
      u"Мёртвая зона: " + Number(p.deadzone), u"Скорость курсора: " + Number(static_cast<int>(p.pointer_speed)),
      u"Инверсия X: " + (p.invert_x ? yes : no), u"Инверсия Y: " + (p.invert_y ? yes : no),
      u"Ускорение: " + (p.acceleration ? yes : no), u"Поменять A/B: " + (p.swap_confirm_cancel ? yes : no)};
  for (unsigned i = 0; i < 7; ++i) text += (i == preferences.row ? u"> " : u"  ") + rows[i] + u"\n";
  return pas::WideString(text.c_str());
}
inline GI_Label::TLabelGI* FirstLabel(GI_MessageLoop::TObjectGI* root) {
  if (!root) return nullptr;
  if (auto* label = pas::class_cast_if<GI_Label::TLabelGI*>(root)) return label;
  for (auto* child = root->FirstChild; child; child = child->NextSibling)
    if (auto* label = FirstLabel(child)) return label;
  return nullptr;
}
inline void Adjust(int direction) {
  auto& p = preferences.pending;
  switch (preferences.row) {
    case 0: p.profile = p.profile == controller_profiles::Profile::Hybrid ? controller_profiles::Profile::Cursor : controller_profiles::Profile::Hybrid; break;
    case 1: p.deadzone = std::clamp(p.deadzone + direction * 1000, 0, 30000); break;
    case 2: {
      const int speeds[]{350, 650, 1000};
      int selected = direction > 0 ? speeds[0] : speeds[2];
      if (direction > 0) { for (int speed : speeds) if (speed > p.pointer_speed) { selected = speed; break; } }
      else { for (int i = 2; i >= 0; --i) if (speeds[i] < p.pointer_speed) { selected = speeds[i]; break; } }
      p.pointer_speed = selected; break;
    }
    case 3: p.invert_x = !p.invert_x; break;
    case 4: p.invert_y = !p.invert_y; break;
    case 5: p.acceleration = !p.acceleration; break;
    case 6: p.swap_confirm_cancel = !p.swap_confirm_cancel; break;
  }
}
inline void OpenPreferences(GI_MessageLoop::TMessageLoopGI* parent) {
  if (preferences.active) return;
  preferences.active = true; preferences.row = 0; preferences.pending = controller_profiles::Get();
  pas::ScopeExit close = []() noexcept { preferences.active = false; };
  const auto result = GI_MessageBox::ShowMessageBoxGI(parent, Summary(), GI_MessageBox::mbgOK | GI_MessageBox::mbgCancel, 0, 0, 0);
  if (result == GI_MessageBox::mbgResultOK) {
    controller_profiles::Set(preferences.pending);
    if (!controller_profile_storage::Save(preferences.pending)) {
      stage_log::Log("controller settings persistence failed; in-memory settings retained");
      preferences.active = false;
      GI_MessageBox::ShowMessageBoxGI(parent,
          pas::WideString(u"Не удалось сохранить параметры контроллера. Они действуют до выхода из игры. Повторите сохранение позже."),
          GI_MessageBox::mbgOK, 0, 0, 0);
    }
  }
}

inline GI_MessageLoop::TObjectGI* SelectedControl(const Scope& state) {
  for (const auto& entry : state.entries)
    if (entry.node.id == state.selected) return entry.control;
  return nullptr;
}

inline bool NavigateSettingsList(fCfgSettings::TfCfgSettings* settings, Action action, Scope& state) {
  if (action != Action::NavigateUp && action != Action::NavigateDown) return false;
  auto* selected = SelectedControl(state);
  if (!selected || !settings->ContentPanel) return false;
  auto* panel = pas::class_cast_if<GI_PanelScrollBar::TPanelScrollBarGI*>(
      settings->ContentPanel->FindByNameRecursive(u"PanelSet"sv));
  auto* group = selected->Parent;
  if (!panel || !group || group->Parent != panel) return false;

  // Settings controls are siblings inside the active group, including those
  // clipped by PanelSet. Navigate their complete content geometry.
  std::vector<controller_focus::Node> options;
  for (auto* control = group->FirstChild; control; control = control->NextSibling) {
    if (!control->Active || control->HitTestDisabled || !Callable(control)) continue;
    const auto box = control->GetLocalBounds();
    options.push_back({reinterpret_cast<std::uintptr_t>(control), box.Left, box.Top,
                       box.Right - box.Left, box.Bottom - box.Top, true});
  }
  const auto direction = action == Action::NavigateUp ?
      controller_focus::Direction::Up : controller_focus::Direction::Down;
  const auto next = controller_focus::Navigate(options, state.selected, direction);
  if (!next || next == state.selected) return false;
  auto* target = reinterpret_cast<GI_MessageLoop::TObjectGI*>(static_cast<std::uintptr_t>(next));
  const auto bounds = target->GetLocalBounds();
  const auto top_left = panel->ToLocalPoint(group->ToAbsolutePoint({bounds.Left, bounds.Top}));
  const auto bottom_right = panel->ToLocalPoint(group->ToAbsolutePoint({bounds.Right, bounds.Bottom}));
  InvalidateFocus(state.owner, state.selected);
  panel->ScrollRectIntoView({top_left.X, top_left.Y, bottom_right.X, bottom_right.Y});
  state.selected = next;
  Refresh(settings);
  InvalidateFocus(state.owner, state.selected);
  return true;
}

template<class IsRow>
inline GI_MessageLoop::TObjectGI* NextListRow(GI_PanelScrollBar::TPanelScrollBarGI* list,
    GI_MessageLoop::TObjectGI* selected, bool down, IsRow is_row) {
  const int current = selected ? selected->GetLocalBounds().Top : 0;
  GI_MessageLoop::TObjectGI* next = nullptr;
  int next_top{};
  for (auto* row = list->FirstChild; row; row = row->NextSibling) {
    if (!row->Active || row->HitTestDisabled || !is_row(row)) continue;
    const int top = row->GetLocalBounds().Top;
    if (selected && (down ? top <= current : top >= current)) continue;
    if (!next || (down ? top < next_top : top > next_top)) {
      next = row;
      next_top = top;
    }
  }
  return next;
}

inline void FocusListRow(Scope& state, GI_PanelScrollBar::TPanelScrollBarGI* list,
                         GI_MessageLoop::TObjectGI* row) {
  const auto id = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(row));
  InvalidateFocus(state.owner, state.selected);
  list->ScrollRectIntoView(row->GetLocalBounds());
  state.selected = id;
  Refresh(state.owner);
  InvalidateFocus(state.owner, state.selected);
}

inline bool NavigateSaveList(Action action, Scope& state) {
  if (action != Action::NavigateUp && action != Action::NavigateDown) return false;
  auto* selected = SaveSlotRow(SelectedControl(state));
  if (!selected) return false;
  auto* list = pas::class_cast_if<GI_PanelScrollBar::TPanelScrollBarGI*>(selected->Parent);
  if (!list) return false;
  auto* next = NextListRow(list, selected, action == Action::NavigateDown,
                         [](auto* row) { return SaveSlotRow(row) == row; });
  if (!next) return false;
  FocusListRow(state, list, next);
  return true;
}

template<class Selector, std::size_t TabCount>
inline bool SwitchSelectorTab(Selector* selector, Action action, Scope& state,
                              const std::u16string_view (&tabs)[TabCount]) {
  if (!selector->ContentPanel || selector->Category < 0 ||
      static_cast<std::size_t>(selector->Category) >= TabCount) return false;
  const auto index = (static_cast<std::size_t>(selector->Category) +
                      (action == Action::PrevTab ? TabCount - 1 : 1)) % TabCount;
  auto* button = selector->ContentPanel->FindByNameRecursive(tabs[index]);
  if (!button || !button->Active || button->HitTestDisabled || !Callable(button)) return false;
  const auto id = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(button));
  InvalidateFocus(selector, state.selected);
  selector->SelectCategory(button);
  state.selected = id;
  Refresh(selector);
  InvalidateFocus(selector, state.selected);
  return true;
}

inline bool NavigateQuestSelector(fLoadQuest::TfLoadQuest* selector, Action action, Scope& state) {
  if (action == Action::PrevTab || action == Action::NextTab) {
    constexpr std::u16string_view tabs[]{u"ButGroup0", u"ButGroup1", u"ButGroup2"};
    return SwitchSelectorTab(selector, action, state, tabs);
  }
  if (action != Action::NavigateUp && action != Action::NavigateDown) return false;
  auto* selected = SelectedControl(state);
  if (!QuestSelectorRow(selected)) return false;
  auto* list = pas::class_cast_if<GI_PanelScrollBar::TPanelScrollBarGI*>(selected->Parent);
  if (!list) return false;
  auto* next = NextListRow(list, selected, action == Action::NavigateDown, [selector](auto* row) {
    return QuestSelectorRow(row) == selector && QuestEntryUnlocked(selector, row);
  });
  if (!next) return false;
  FocusListRow(state, list, next);
  return true;
}

inline bool NavigateArcadeSelector(fLoadAB::TfLoadAB* selector, Action action, Scope& state) {
  if (action == Action::PrevTab || action == Action::NextTab) {
    constexpr std::u16string_view tabs[]{u"ButGroup0", u"ButGroup1"};
    return SwitchSelectorTab(selector, action, state, tabs);
  }
  if (action != Action::NavigateUp && action != Action::NavigateDown) return false;
  auto* selected = SelectedControl(state);
  if (!ArcadeSelectorRow(selected)) return false;
  auto* list = pas::class_cast_if<GI_PanelScrollBar::TPanelScrollBarGI*>(selected->Parent);
  if (!list) return false;
  auto* next = NextListRow(list, selected, action == Action::NavigateDown,
                         [selector](auto* row) { return ArcadeSelectorRow(row) == selector; });
  if (!next) return false;
  FocusListRow(state, list, next);
  return true;
}

inline bool NavigatePlanetQuest(fPlanetQuest::TfPlanetQuest* quest, Action action, Scope& state) {
  if (!quest->ContentPanel) return false;
  if (action == Action::PrevTab || action == Action::NextTab) {
    auto* text = pas::class_cast_if<GI_PanelScrollBar::TPanelScrollBarGI*>(
        quest->ContentPanel->FindByNameRecursive(u"MessageWindow"sv));
    if (text && text->Active && text->IsVerticalScrollbarEnabled()) {
      auto* scrollbar = text->VerticalScrollBar;
      const auto step = static_cast<std::int64_t>(scrollbar->SmallChange);
      const auto offset = scrollbar->Position + (action == Action::PrevTab ? -step : step);
      scrollbar->SetPosition_2(static_cast<std::int32_t>(std::clamp<std::int64_t>(offset, INT32_MIN, INT32_MAX)));
    }
    return true;
  }
  if (action != Action::NavigateUp && action != Action::NavigateDown) return false;
  auto* list = pas::class_cast_if<GI_PanelScrollBar::TPanelScrollBarGI*>(
      quest->ContentPanel->FindByNameRecursive(u"ActionListWindow"sv));
  if (!list || !list->Active) return false;
  auto* selected = SelectedControl(state);
  if (!selected || !PlanetQuestChoice(selected)) selected = nullptr;
  auto* next = NextListRow(list, selected, action == Action::NavigateDown, PlanetQuestChoice);
  if (!next) return selected != nullptr;
  FocusListRow(state, list, next);
  return true;
}

inline bool ScrollShipInventory(Scope& state, Action action) {
  if (action != Action::PrevTab && action != Action::NextTab) return false;
  auto* ship = pas::class_cast_if<fShip2::TfShip2*>(state.owner);
  if (!ship) return false;
  const bool next = action == Action::NextTab;
  auto* selected = SelectedControl(state);
  const bool storage = selected && pas::view(selected->ControlName).starts_with(u"Storage_");
  const bool expanded = ship->RemoteHoldMode;
  const auto name = storage ? (next ? u"Storage_Down"sv : u"Storage_Up"sv) :
      expanded ? (next ? u"DownRH"sv : u"UpRH"sv) : (next ? u"S_Right"sv : u"S_Left"sv);
  if (!ship->ContentPanel) return true;
  const auto* arrow = pas::class_cast_if<GI_GraphButton::TGraphButtonGI*>(ship->ContentPanel->FindByNameRecursive(name));
  if (!arrow || !arrow->Active || arrow->HitTestDisabled || arrow->Disabled) return true;
  // Use one bounded step. The pointer button's press handlers also start a repeat timer.
  if (storage) {
    const auto offset = ship->StorageFirstSlot;
    if (next) ship->ScrollStorageDown(nullptr);
    else ship->ScrollStorageUp(nullptr);
    if (ship->StorageFirstSlot != offset) {
      Refresh(ship);
      const auto is_storage = [](const Entry& entry) {
        return pas::view(entry.control->ControlName).starts_with(u"Storage_");
      };
      if (std::none_of(state.entries.begin(), state.entries.end(), [&](const Entry& entry) {
            return entry.node.id == state.selected && is_storage(entry);
          })) {
        const auto candidate = std::find_if(state.entries.begin(), state.entries.end(), is_storage);
        if (candidate != state.entries.end()) {
          InvalidateFocus(ship, state.selected);
          state.selected = candidate->node.id;
          InvalidateFocus(ship, state.selected);
        }
      }
    }
  } else if (expanded) {
    ship->ScrollRemoteHoldTimer(nullptr, next);
  } else {
    ship->ScrollHoldTimer(nullptr, next);
  }
  return true;
}

inline bool NavigateGalaxy(GI_MessageLoop::TMessageLoopGI* loop, Action action) {
  if (action != Action::PrevTab && action != Action::NextTab && action != Action::OpenContextAction) return false;
  auto* map = pas::class_cast_if<fGalaxy2::TfGalaxy2*>(loop);
  if (!map || !map->MapPanel || !map->MapPanel->Active || map->ViewMode == 1 || map->CreateMarkerMode ||
      !pas::assigned(map->MapPanel->LeftButtonDownCallback) || !aGalaxy::Galaxy || !aPlayer::GetPlayer()) return false;
  auto* current = aPlayer::GetPlayer()->CurrentStar;
  if (!current) return false;
  const auto point = [map](const aGalaxy::TStar* star) {
    return map->MapPanel->ToAbsolutePoint(map->GalaxyPointToMapPoint(star->Position));
  };
  const auto selectable = [map](WindowsSdk::TPoint location) {
    return map->MapPanel->ContainsPoint(location) && !map->MapPanel->IsOccludedAtPoint(location);
  };
  if (action == Action::OpenContextAction) {
    const auto location = point(current);
    if (selectable(location)) map->MapPanel->LeftButtonDownCallback(map->MapPanel, 0, location);
    return true;
  }
  const auto key = [](const aGalaxy::TStar* star) {
    return std::tuple{star->Position.X, star->Position.Y, star->Id};
  };
  const auto origin = key(map->SelectedJumpStar ? map->SelectedJumpStar : current);
  const bool next = action == Action::NextTab;
  const auto before = [next](const auto& a, const auto& b) { return next ? a < b : b < a; };
  const aGalaxy::TStar* nearest = nullptr;
  const aGalaxy::TStar* wrap = nullptr;
  auto* stars = aGalaxy::Galaxy->Stars;
  if (!stars) return true;
  for (int index = 0; index < pas::list_count(stars); ++index) {
    auto* star = pas::list_at<aGalaxy::TStar>(stars, index);
    if (!star->IsConstellationVisible()) continue;
    const auto position = key(star);
    const bool wraps = !wrap || before(position, key(wrap));
    const bool advances = before(origin, position) && (!nearest || before(position, key(nearest)));
    if ((!wraps && !advances) || !selectable(point(star))) continue;
    if (wraps) wrap = star;
    if (advances) nearest = star;
  }
  const auto* target = nearest ? nearest : wrap;
  if (target) map->MapPanel->LeftButtonDownCallback(map->MapPanel, 0, point(target));
  return true;
}

inline SystemObjectId SystemTargetId(const aShip::TShip* ship) {
  return {false, static_cast<std::uint32_t>(ship->Id)};
}

inline SystemObjectId SystemTargetId(const aPlanet::TPlanet* planet) {
  return {true, planet->Id};
}

inline void ClearSystemTarget(Scope& state) {
  if (!state.system_target) return;
  state.system_target.reset();
  InvalidateFocus(state.owner, state.selected);
}

inline bool NavigateSystemTargets(Scope& state, Action action) {
  const bool cycle = action == Action::PrevTab || action == Action::NextTab;
  const bool activate = action == Action::Confirm || action == Action::OpenContextAction;
  if (!cycle && (!state.system_target || !activate)) {
    ClearSystemTarget(state);
    return false;
  }
  auto* map = pas::class_cast_if<fStarMap::TfStarMap*>(state.owner);
  if (!map || map->Mode != fStarMap::smmOrders || !map->MapControls || !map->MapControls->Active ||
      !map->MainPanel || map->MainPanel->NavigationLocked || !map->CursorControl ||
      !aGalaxy::PlayerStar || !aPlayer::GetPlayer()) {
    ClearSystemTarget(state);
    return false;
  }
  struct Target {
    SystemObjectId id;
    pas::Object* object;
    WindowsSdk::TPoint world;
    int radius;
    bool can_center;
  };
  const auto& bounds = GR_Main::ScrollInteriorRect;
  if (bounds.Left >= bounds.Right || bounds.Top >= bounds.Bottom) return false;
  std::vector<Target> targets;
  const auto collect_targets = [&](auto* list, auto* type) {
    using Object = std::remove_pointer_t<decltype(type)>;
    for (int index = 0; index < pas::list_count(list); ++index) {
      auto* object = pas::list_at<Object>(list, index);
      if (!object || !object->Graphic || !object->Graphic->IsAttachedToSpace()) continue;
      if (map->ScannerSelectionActive) {
        if constexpr (std::is_same_v<Object, aShip::TShip>) {
          if (object == aPlayer::GetPlayer() || object->NoScan || pas::class_cast_if<aRuins::TRuins*>(object)) continue;
        } else {
          continue;
        }
      }
      const auto id = SystemTargetId(object);
      if (!cycle && state.system_target != id) continue;
      auto position = object->Graphic->Position;
      int radius = 0;
      if constexpr (std::is_same_v<Object, aPlanet::TPlanet>) {
        if (!object->Graphic->IsRuins) {
          position = object->GetPosition();
          radius = object->GraphicRadius;
        }
      }
      const auto world = EC_Struct::TruncatePointF(position);
      const auto center = map->MapControls->ToAbsolutePoint(world);
      const bool visible = center.X + radius >= bounds.Left && center.X - radius < bounds.Right &&
          center.Y + radius >= bounds.Top && center.Y - radius < bounds.Bottom;
      const bool can_center = cycle && (radius > 0 || object == static_cast<pas::Object*>(aPlayer::GetPlayer()));
      if (visible || can_center) targets.push_back({id, object, world, radius, can_center});
    }
  };
  collect_targets(aGalaxy::PlayerStar->Ships, static_cast<aShip::TShip*>(nullptr));
  collect_targets(aGalaxy::PlayerStar->Planets, static_cast<aPlanet::TPlanet*>(nullptr));
  // The host game already resolves overlap, occlusion and hit testing.
  // Prefer object centres and allow a visible part of a planet to be targeted.
  const auto precedes = [action](const Target& left, const Target& right) {
    return action == Action::PrevTab ? left.id > right.id : left.id < right.id;
  };
  std::sort(targets.begin(), targets.end(), precedes);
  if (cycle && state.system_target) {
    const auto first = std::upper_bound(targets.begin(), targets.end(),
        Target{*state.system_target, nullptr, {}, 0, false}, precedes);
    std::rotate(targets.begin(), first, targets.end());
  }
  const auto previous = map->GetCursorPoint();
  // The current hover panel may cover the next object's hit area.
  if (map->DisplayedObject) map->ShowObjectInfo(nullptr);
  for (const auto& target : targets) {
    const auto camera = map->GetMapCenter();
    auto center = map->MapControls->ToAbsolutePoint(target.world);
    const bool recenter = target.can_center &&
        (center.X < bounds.Left || center.X >= bounds.Right || center.Y < bounds.Top || center.Y >= bounds.Bottom);
    if (recenter) {
      map->SetMapCenterManually(target.world);
      center = map->MapControls->ToAbsolutePoint(target.world);
    }
    const auto step = target.radius / 2;
    const WindowsSdk::TPoint offsets[]{{0, 0}, {step, 0}, {-step, 0}, {0, step}, {0, -step}};
    for (const auto offset : offsets) {
      const WindowsSdk::TPoint point{
          std::clamp(center.X + offset.X, bounds.Left, bounds.Right - 1),
          std::clamp(center.Y + offset.Y, bounds.Top, bounds.Bottom - 1)};
      map->CursorControl->SetPosition(point);
      if (map->FindObjectAtCursor() == target.object) {
        win32_compat::WarpInputCursor(point.X, point.Y);
        if (cycle) {
          InvalidateFocus(map, state.selected);
          state.system_target = target.id;
          map->ShowObjectInfo(target.object);
        } else {
          ClearSystemTarget(state);
          if (action == Action::Confirm) map->MapLeftButtonDown(map->MapControls, 0, point);
          else map->MapRightButtonDown(map->MapControls, 0, point);
        }
        return true;
      }
      if (step == 0) break;
    }
    if (recenter) map->SetMapCenterManually(camera);
  }
  map->CursorControl->SetPosition(previous);
  ClearSystemTarget(state);
  return activate;
}

inline bool Process(GI_MessageLoop::TMessageLoopGI* loop, std::uint32_t message,
                    std::uint32_t wparam, std::int32_t lparam) {
  if (message != controller_messages::kMessage) return false;
  if (!active || active->owner != loop || wparam >= static_cast<unsigned>(Action::Count)) return true;
  const auto action = static_cast<Action>(wparam);
  const auto edge = static_cast<Edge>(lparam);
  if (action == Action::ToggleNavigationMode) {
    ClearSystemTarget(*active);
    CloseShipInspection(*active);
    InvalidateFocus(loop, active->selected);
    active->focus = edge == Edge::FocusMode;
    win32_compat::CancelActivePointerForMode(loop);
    InvalidateFocus(loop, active->selected);
    return true;
  }
  if (edge != Edge::Pressed && edge != Edge::Repeat) return true;
  if (action == Action::CenterCamera) {
    ClearSystemTarget(*active);
    auto* map = pas::class_cast_if<fStarMap::TfStarMap*>(loop);
    if (edge == Edge::Pressed && map && map->Mode == fStarMap::smmOrders && map->CenterShipButton &&
        map->CenterShipButton->Active && !map->CenterShipButton->Disabled && aPlayer::GetPlayer())
      map->CenterShipClicked(map->CenterShipButton);
    return true;
  }
  if (active->ship_inspection) {
    if (action == Action::Inspect && edge != Edge::Pressed) return true;
    CloseShipInspection(*active);
    if (action == Action::Inspect) return true;
  }
  if (action == Action::OpenControllerSettings) { if (edge == Edge::Pressed) OpenPreferences(loop); return true; }
  if (preferences.active) if (auto* dialog = pas::class_cast_if<GI_MessageBox::TMessageBoxGI*>(loop)) {
    if (action == Action::Confirm) dialog->AcceptClick(nullptr);
    else if (action == Action::Cancel) dialog->CancelClick(nullptr);
    else {
      if (action == Action::NavigateUp) preferences.row = (preferences.row + 6) % 7;
      if (action == Action::NavigateDown) preferences.row = (preferences.row + 1) % 7;
      if (action == Action::NavigateLeft || action == Action::PrevTab) Adjust(-1);
      if (action == Action::NavigateRight || action == Action::NextTab) Adjust(1);
      if (action == Action::Inspect) { preferences.pending = controller_profiles::Settings{}; preferences.row = 0; }
      if (auto* label = FirstLabel(loop->ContentPanel)) label->SetText(Summary());
      loop->InvalidateViewport();
    }
    return true;
  }
  if (auto* quantity = pas::class_cast_if<fCount2::TfCount2*>(loop)) {
    if (action == Action::NavigateLeft || action == Action::NavigateRight) {
      // Use the original bounded single-step operation; unlike mouse-down it
      // does not create a repeat timer needing a later mouse-up.
      quantity->MainPanelKeyDown(quantity->GetByName(u"MainPanel"sv),
          action == Action::NavigateLeft ? WindowsSdk::VK_LEFT : WindowsSdk::VK_RIGHT);
      char diagnostic[160]{};
      std::snprintf(diagnostic, sizeof(diagnostic), "controller quantity value=%d minimum=%d maximum=%d limit=%d",
          quantity->Value, quantity->Minimum, quantity->Maximum, quantity->Limit);
      stage_log::Log(diagnostic);
      return true;
    }
  }
  Refresh(loop);
  if (ScrollShipInventory(*active, action)) return true;
  if (NavigateGalaxy(loop, action)) return true;
  if (NavigateSystemTargets(*active, action)) return true;
  if (auto* quest = pas::class_cast_if<fPlanetQuest::TfPlanetQuest*>(loop))
    if (NavigatePlanetQuest(quest, action, *active)) return true;
  if (auto* selector = pas::class_cast_if<fLoadQuest::TfLoadQuest*>(loop))
    if (NavigateQuestSelector(selector, action, *active)) return true;
  if (auto* selector = pas::class_cast_if<fLoadAB::TfLoadAB*>(loop))
    if (NavigateArcadeSelector(selector, action, *active)) return true;
  if (active->entries.empty()) return true;
  if (auto* settings = pas::class_cast_if<fCfgSettings::TfCfgSettings*>(loop))
    if (NavigateSettingsList(settings, action, *active)) return true;
  if (NavigateSaveList(action, *active)) return true;
  if (action == Action::NavigateLeft || action == Action::NavigateRight) {
    for (const auto& entry : active->entries) if (entry.node.id == active->selected) {
      if (auto* slider = SettingsSlider(entry.control)) {
        const auto step = static_cast<std::int64_t>(std::max(1, slider->Step));
        const auto requested = slider->Position + (action == Action::NavigateLeft ? -step : step);
        slider->SetPosition_2(static_cast<int>(std::clamp<std::int64_t>(
            requested, slider->Minimum, slider->Maximum)));
        return true;
      }
      break;
    }
  }
  using D = controller_focus::Direction;
  if (action == Action::NavigateUp || action == Action::NavigateDown ||
      action == Action::NavigateLeft || action == Action::NavigateRight ||
      action == Action::PrevTab || action == Action::NextTab) {
    InvalidateFocus(loop, active->selected);
    const D direction = action == Action::NavigateUp ? D::Up : action == Action::NavigateDown ? D::Down :
        action == Action::NavigateLeft || action == Action::PrevTab ? D::Left : D::Right;
    active->selected = controller_focus::Navigate(active->graph, active->selected, direction);
    InvalidateFocus(loop, active->selected);
    return true;
  }
  for (const auto& entry : active->entries) if (entry.node.id == active->selected) {
    char diagnostic[160]{};
    std::snprintf(diagnostic, sizeof(diagnostic), "controller native action=%s target=%llx edge=%d",
        controller_actions::Name(action), static_cast<unsigned long long>(entry.node.id), static_cast<int>(edge));
    stage_log::Log(diagnostic);
    if (action == Action::Confirm && edge == Edge::Pressed) {
      if (PlanetQuestChoice(entry.control)) {
        // The original answer handler replaces the list. An allocator can
        // reuse the address of an old row for a different answer on the next page.
        InvalidateFocus(loop, active->selected);
        active->selected = 0;
        active->quest_answer_initialized = false;
      }
      Activate(entry.control);
    }
    else if (action == Action::Inspect) {
      auto* ship = pas::class_cast_if<fShip2::TfShip2*>(loop);
      if (ship && ship->SelectedHoldKind == fShip2::phkEmpty && ShipInventoryAction(entry.control) &&
          edge == Edge::Pressed) {
        active->ship_inspection = WindowsSdk::TPoint{entry.node.x + entry.node.width / 2,
                                                   entry.node.y + entry.node.height / 2};
        ship->ShowItemInfo();
      } else if (pas::assigned(entry.control->HelpCallback)) entry.control->HelpCallback(entry.control, false);
    }
    else if (action == Action::OpenContextAction && pas::assigned(entry.control->RightButtonDownCallback))
      entry.control->RightButtonDownCallback(entry.control, 0, {entry.node.x + entry.node.width / 2, entry.node.y + entry.node.height / 2});
    break;
  }
  return true;
}

inline void Draw(GI_MessageLoop::TMessageLoopGI* loop) {
  if (!active || active->owner != loop || active->system_target || !input_platform::UiFocusMode()) return;
  const auto* node = controller_focus::Find(active->graph, active->selected);
  auto* buffer = GR_Main::ScreenRenderBuffer;
  if (!node || !buffer || !buffer->GetPixels() || buffer->Width <= 0 || buffer->Height <= 0 ||
      buffer->PitchBytes < buffer->Width * 2) return;
  const auto left = std::clamp(node->x - 2, 0, buffer->Width - 1);
  const auto top = std::clamp(node->y - 2, 0, buffer->Height - 1);
  const auto right = std::clamp(node->x + node->width + 1, 0, buffer->Width - 1);
  const auto bottom = std::clamp(node->y + node->height + 1, 0, buffer->Height - 1);
  for (int y = top; y <= bottom; ++y) {
    auto* row = reinterpret_cast<std::uint16_t*>(static_cast<unsigned char*>(buffer->GetPixels()) + std::size_t(y) * buffer->PitchBytes);
    if (y == top || y == bottom) for (int x = left; x <= right; ++x) row[x] = 0xffe0;
    else { row[left] = 0xffe0; row[right] = 0xffe0; }
  }
  active->painted_focus = FocusDamage(*node);
}
} // namespace srhd_awa::platform::controller_ui
