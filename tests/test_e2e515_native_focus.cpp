#include "controller_screen_context.hpp"
#include "renderer_platform.hpp"
#include "win32_compat_window.hpp"
#include "units/GI_GraphButton.hpp"
#include "units/fTalk.hpp"
#include "units/GI_Edit.hpp"
#include "units/GI_PanelScrollBar.hpp"
#include "units/GI_Panel.hpp"
#include "units/GI_CountBar.hpp"
#include "types/GR_Rect.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <cstdio>

using namespace srhd_awa::platform;
namespace {
unsigned clicked[4]{};
unsigned context_clicked{};
unsigned choice_edge{};
unsigned slots_selected{};
unsigned settings_slider_changes{};
unsigned inventory_activations{};
void Click(GI_MessageLoop::TObjectGI* sender) { ++clicked[sender->UserIndex]; }
void ContextClick(GI_MessageLoop::TObjectGI*, std::uint32_t, WindowsSdk::TPoint) { ++context_clicked; }
void ChoicePress(GI_MessageLoop::TObjectGI*, std::uint32_t, WindowsSdk::TPoint) { assert(choice_edge == 0); choice_edge = 1; }
void ChoiceRelease(GI_MessageLoop::TObjectGI*, std::uint32_t, WindowsSdk::TPoint) { assert(choice_edge == 1); choice_edge = 2; }
void ChoiceResult(std::int32_t) {}
void SettingsSliderChanged(GI_MessageLoop::TObjectGI*) { ++settings_slider_changes; }
void InventoryActivate(GI_MessageLoop::TObjectGI* sender, std::uint32_t keys, WindowsSdk::TPoint point) {
  assert(keys == 0 && sender->ContainsPoint(point));
  assert(point.X == sender->HitTestBounds.Left + 20 && point.Y == sender->HitTestBounds.Top + 10);
  ++inventory_activations;
}
void SlotSelect(GI_MessageLoop::TObjectGI* sender, std::uint32_t, WindowsSdk::TPoint) {
  ++slots_selected;
  auto* owner = pas::class_cast_if<fSaveManager::TfSaveManager*>(sender->MessageLoop);
  assert(owner); owner->SelectedSlot = static_cast<std::int32_t>(sender->UserValue);
  pas::class_cast_if<GI_Edit::TEditGI*>(sender->FirstChild)->SetText(pas::WideString(u"original"));
}
GI_GraphButton::TGraphButtonGI* Button(GI_MessageLoop::TObjectGI* root, int index, int x, int y) {
  auto* button = pas::construct_call<GI_GraphButton::TGraphButtonGI>(GI_GraphButton::TGraphButtonGI_Create, root);
  button->UserIndex = index;
  button->SetPosition({x,y}); button->SetSize({40,20});
  button->HitKind = GI_GraphButton::gbhRect;
  button->UpCallback = pas::bind_static_method<&Click>(root->MessageLoop);
  return button;
}
}
int main() {
  namespace ui = controller_ui;
  using controller_actions::Context;
  renderer_platform::RendererConfig config;
  config.game_width = 256; config.game_height = 160; config.minimap_buffer_size = 8;
  assert(renderer_platform::InitializeSoftwareRenderer(config, nullptr));
  const auto fixture = std::filesystem::current_path() / "focus-user";
  user_root::SetRoot(fixture.string()); assert(user_root::EnsureLayout());
  controller_profiles::ResetDefaults();
  auto* loop = pas::construct_call<GI_MessageLoop::TMessageLoopGI>(GI_MessageLoop::TMessageLoopGI_Create);
  loop->RootUiObject = pas::construct_call<GI_MessageLoop::TObjectGI>(GI_MessageLoop::TObjectGI_Create, nullptr);
  loop->RootUiObject->MessageLoop = loop; loop->ContentPanel = loop->RootUiObject;
  loop->RootUiObject->LeftButtonDownCallback = pas::bind_static_method<&ContextClick>(loop);
  loop->ViewportRect = {0,0,256,160}; loop->RootUiObject->SetSize({256,160});
  auto* first = Button(loop->RootUiObject, 0, 10, 10); first->ControlName = pas::WideString(u"New");
  first->RightButtonDownCallback = pas::bind_static_method<&ContextClick>(loop);
  auto* second = Button(loop->RootUiObject, 1, 10, 50);
  auto* disabled = Button(loop->RootUiObject, 2, 80, 10);
  disabled->Kind = GI_GraphButton::gbkDisable; disabled->Disabled = true;
  auto* hidden = Button(loop->RootUiObject, 3, 80, 50); hidden->Active = false;
  loop->RootUiObject->UpdateAbsolutePosition(); loop->RootUiObject->UpdateSubtreeHitBounds();
  const auto window = win32_compat::RegisterMainWindow(nullptr, 256, 160);
  using Peek = std::int32_t (*)(Windows::TMsg*, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t);
  const auto peek = reinterpret_cast<Peek>(win32_compat::ResolveMessageImport("user32.dll", "PeekMessageW"));
  Windows::TMsg message{};
  auto drain = [&] {
    unsigned delivered = 0;
    while (peek(&message, 0, controller_messages::kMessage, controller_messages::kMessage, 1)) {
      loop->ProcessWindowMessage(message.message, message.wParam, message.lParam);
      assert(++delivered < 100);
    }
    return delivered;
  };
  {
    win32_compat::InputContextScope input(Context::MainMenu, loop, &controller_screen_context::Release);
    ui::Scope scope(loop); ui::Refresh(loop);
    assert(scope.entries.size() == 2 && scope.selected == reinterpret_cast<std::uintptr_t>(first));
    const auto initial_sample = win32_compat::InjectHostInputTracked({});
    assert(!win32_compat::HostInputConsumed(initial_sample));
    drain();
    assert(win32_compat::HostInputConsumed(initial_sample));
    GR_Main::ScreenRenderBuffer->FillPixels16(0);
    loop->FinishQueuedDraw();
    const auto* row = reinterpret_cast<const std::uint16_t*>(
        static_cast<const unsigned char*>(GR_Main::ScreenRenderBuffer->GetPixels()) + 8 * GR_Main::ScreenRenderBuffer->PitchBytes);
    assert(row[8] == 0xffe0); // Actual RGB565 focus frame, through effective FinishQueuedDraw.
    loop->UpdateRects->Clear();
    first->SetPosition({120, 20});
    loop->RootUiObject->UpdateAbsolutePosition();
    loop->RootUiObject->UpdateSubtreeHitBounds();
    ui::Refresh(loop);
    const auto queued = [&](int x, int y) {
      for (auto* rect = loop->UpdateRects->FirstRect; rect; rect = rect->Next) {
        const auto bounds = rect->Bounds;
        if (x >= bounds.Left && x < bounds.Right && y >= bounds.Top && y < bounds.Bottom) return true;
      }
      return false;
    };
    assert(queued(8, 8) && queued(118, 18));
    assert(scope.selected == reinterpret_cast<std::uintptr_t>(first));
    loop->FinishQueuedDraw();
    loop->UpdateRects->Clear();
    ui::Refresh(loop);
    assert(!loop->UpdateRects->FirstRect);
    first->SetPosition({10, 10});
    loop->RootUiObject->UpdateAbsolutePosition();
    loop->RootUiObject->UpdateSubtreeHitBounds();
    ui::Refresh(loop);
    input_platform::RawInput raw{}; raw.a = true;
    win32_compat::InjectHostInput(raw); assert(drain() == 1);
    assert(clicked[0] == 1 && !peek(&message,0,0x201,0x201,1));
    assert(drain() == 0 && clicked[0] == 1); // Held A does not confirm again.
    raw = {}; win32_compat::InjectHostInput(raw); drain();
    raw.y = true; win32_compat::InjectHostInput(raw); drain();
    assert(context_clicked == 1 && !peek(&message,0,0x204,0x204,1));
    assert(drain() == 0 && context_clicked == 1);
    raw = {}; win32_compat::InjectHostInput(raw); drain();
    raw.dpad_down = true; win32_compat::InjectHostInput(raw); drain();
    assert(scope.selected == reinterpret_cast<std::uintptr_t>(second));
    raw = {}; win32_compat::InjectHostInput(raw); drain();
    raw.a = true; win32_compat::InjectHostInput(raw); drain();
    assert(clicked[1] == 1 && !clicked[2] && !clicked[3]);
    raw = {}; win32_compat::InjectHostInput(raw); drain();
    first->Down = true;
    raw.right_stick_x = 32767; win32_compat::InjectHostInput(raw); drain();
    assert(!scope.focus && !first->Down && clicked[0] == 1);
    const auto selected = scope.selected;
    {
      win32_compat::InputContextScope modal(Context::ModalDialog, nullptr, nullptr);
      ui::Scope child(nullptr);
    }
    assert(ui::active == &scope && scope.selected == selected);
    controller_profiles::Settings cursor;
    cursor.profile = controller_profiles::Profile::Cursor;
    assert(controller_profiles::Set(cursor)); ui::Refresh(loop);
    auto* dialog = pas::construct_call<GI_MessageBox::TMessageBoxGI>(GI_MessageLoop::TMessageLoopGI_Create);
    dialog->RootUiObject = pas::construct_call<GI_MessageLoop::TObjectGI>(GI_MessageLoop::TObjectGI_Create, nullptr);
    dialog->RootUiObject->MessageLoop = dialog; dialog->ContentPanel = dialog->RootUiObject;
    dialog->ViewportRect = {0,0,256,160}; dialog->RootUiObject->SetSize({256,160});
    Button(dialog->RootUiObject, 0, 10, 10);
    dialog->RootUiObject->UpdateAbsolutePosition(); dialog->RootUiObject->UpdateSubtreeHitBounds();
    {
      win32_compat::InputContextScope modal(Context::ModalDialog, dialog, nullptr);
      ui::Scope child(dialog); ui::preferences.active = true;
      ui::Refresh(dialog);
      assert(child.focus && child.entries.size() == 1); // Cursor settings still support X/reset without a pointer.
      ui::preferences.active = false;
    }
    pas::free(dialog);
    win32_compat::InjectHostInput({}); drain();
    raw = {}; raw.a = true; win32_compat::InjectHostInput(raw); drain();
    assert(peek(&message,0,0x201,0x201,1)); // Cursor profile uses the original pointer adapter.
    assert(clicked[0] == 1 && clicked[1] == 1);
    win32_compat::InjectHostInput({}); drain();
    assert(controller_profile_storage::Save(cursor));
    controller_profiles::Settings hybrid; hybrid.pointer_speed = 650;
    assert(controller_profile_storage::Save(hybrid)); // Existing target: copy/verify with backup, not rename-overwrite.
    std::ifstream saved(user_root::ConfigDirectory() + "/controller.ini");
    const std::string bytes{std::istreambuf_iterator<char>(saved), {}};
    controller_profiles::Settings parsed;
    assert(controller_profiles::Parse(bytes, parsed) && parsed.pointer_speed == 650);
    std::filesystem::create_directory(user_root::ConfigDirectory() + "/controller.ini.tmp");
    assert(!controller_profile_storage::Save(cursor));
    std::ifstream unchanged(user_root::ConfigDirectory() + "/controller.ini");
    assert(std::string(std::istreambuf_iterator<char>(unchanged), {}) == bytes);
  }
  win32_compat::UnregisterMainWindow(window);
  pas::free(loop);
  auto* talk = pas::construct_call<fTalk::TfTalk>(GI_MessageLoop::TMessageLoopGI_Create);
  talk->RootUiObject = pas::construct_call<GI_MessageLoop::TObjectGI>(GI_MessageLoop::TObjectGI_Create, nullptr);
  talk->RootUiObject->MessageLoop = talk;
  auto* choices = pas::construct_call<GI_MessageLoop::TObjectGI>(GI_MessageLoop::TObjectGI_Create, talk->RootUiObject);
  choices->ControlName = pas::WideString(u"TalkPA");
  auto* row = pas::construct_call<GI_MessageLoop::TObjectGI>(GI_MessageLoop::TObjectGI_Create, choices);
  row->MessageLoop = talk; row->HitTestBounds = {10,10,100,30};
  row->LeftButtonDownCallback = pas::bind_static_method<&ChoicePress>(talk);
  row->LeftButtonUpCallback = pas::bind_static_method<&ChoiceRelease>(talk);
  auto* choice = pas::construct_call<fTalk::TfTalkA>(fTalk::TfTalkA_Create);
  row->UserValue = pointer_payload::Register(talk, choice);
  assert(!ui::Callable(row)); // Greyed choice with neither original transaction is not selectable.
  choice->Callback = pas::bind_static_method<&ChoiceResult>(talk);
  assert(ui::Callable(row)); ui::Activate(row); assert(choice_edge == 2);
  choices->ControlName = pas::WideString(u"OtherPanel");
  assert(!ui::Callable(row)); // Dual-edge controls outside audited dialog rows retain cursor fallback.
  pointer_payload::ReleaseOwner(talk);
  pas::free(choice); pas::free(talk);
  auto* quest = pas::construct_call<fPlanetQuest::TfPlanetQuest>(GI_MessageLoop::TMessageLoopGI_Create);
  quest->RootUiObject = pas::construct_call<GI_MessageLoop::TObjectGI>(GI_MessageLoop::TObjectGI_Create, nullptr);
  quest->RootUiObject->MessageLoop = quest; quest->ContentPanel = quest->RootUiObject;
  quest->ViewportRect = {0,0,256,160}; quest->ContentPanel->SetSize({256,160});
  const auto* leave_quest = Button(quest->ContentPanel, 0, 170, 95);
  const auto scroll_panel = [&](const char16_t* name, int left) {
    auto* panel = pas::construct_call<GI_PanelScrollBar::TPanelScrollBarGI>(
        GI_PanelScrollBar::TPanelScrollBarGI_Create, quest->ContentPanel);
    panel->SetName(pas::WideString(name)); panel->SetPosition({left,0}); panel->SetSize({120,50});
    panel->SetVerticalScrollbarEnabled(true);
    return panel;
  };
  auto* answers = scroll_panel(u"ActionListWindow", 0);
  auto* text = scroll_panel(u"MessageWindow", 125);
  text->VerticalScrollBar->SetSmallChange(8);
  auto* paragraph = pas::construct_call<GI_MessageLoop::TObjectGI>(GI_MessageLoop::TObjectGI_Create, text);
  paragraph->SetSize({75,120}); paragraph->SetPositionModeW(true);
  const auto answer = [&](int top, bool enabled) {
    auto* row = pas::construct_call<GI_MessageLoop::TObjectGI>(GI_MessageLoop::TObjectGI_Create, answers);
    row->SetPosition({0,top}); row->SetSize({75,20}); row->SetPositionModeW(true);
    row->UserValue = enabled ? 1 : 0;
    row->LeftButtonDownCallback = pas::bind_static_method<&ChoicePress>(quest);
    row->LeftButtonUpCallback = pas::bind_static_method<&ChoiceRelease>(quest);
    return row;
  };
  auto* first_answer = answer(0, true);
  const auto* locked_answer = answer(24, false);
  const auto* last_answer = answer(65, true);
  answers->UpdateScrollRanges(); text->UpdateScrollRanges();
  quest->RootUiObject->UpdateAbsolutePosition(); quest->RootUiObject->UpdateSubtreeHitBounds();
  assert(ui::PlanetQuestChoice(first_answer));
  assert(answers->ContainsPoint({37,10}));
  assert(!first_answer->IsOccludedAtPoint({37,10}));
  {
    win32_compat::InputContextScope owner(Context::QuestDialog, quest, nullptr);
    ui::Scope scope(quest);
    first_answer->SetActive(false);
    ui::Refresh(quest);
    assert(scope.selected == reinterpret_cast<std::uintptr_t>(leave_quest));
    first_answer->SetActive(true);
    ui::Refresh(quest);
    using controller_actions::Action;
    const auto press = [&](Action action) {
      assert(ui::Process(quest, controller_messages::kMessage, static_cast<unsigned>(action),
                         static_cast<int>(controller_messages::Edge::Pressed)));
    };
    if (!controller_focus::Find(scope.graph, reinterpret_cast<std::uintptr_t>(first_answer))) {
      const auto& box = first_answer->HitTestBounds;
      std::fprintf(stderr, "quest focus: entries=%zu context=%d row=(%d,%d)-(%d,%d) active=%d disabled=%d offset=(%d,%d)\n",
          scope.entries.size(), static_cast<int>(input_platform::GetInputContext()),
          box.Left, box.Top, box.Right, box.Bottom, first_answer->Active, first_answer->HitTestDisabled,
          answers->ScrollOffset.X, answers->ScrollOffset.Y);
      assert(false);
    }
    assert(scope.selected == reinterpret_cast<std::uintptr_t>(first_answer));
    assert(!controller_focus::Find(scope.graph, reinterpret_cast<std::uintptr_t>(locked_answer)));
    assert(!controller_focus::Find(scope.graph, reinterpret_cast<std::uintptr_t>(last_answer)));
    press(Action::NavigateRight);
    ui::Refresh(quest);
    assert(scope.selected == reinterpret_cast<std::uintptr_t>(leave_quest));
    press(Action::NavigateLeft);
    assert(scope.selected == reinterpret_cast<std::uintptr_t>(first_answer));
    press(Action::NavigateDown);
    assert(scope.selected == reinterpret_cast<std::uintptr_t>(last_answer) && answers->ScrollOffset.Y > 0);
    press(Action::NavigateUp);
    assert(scope.selected == reinterpret_cast<std::uintptr_t>(first_answer) && answers->ScrollOffset.Y == 0);
    press(Action::NextTab);
    assert(text->ScrollOffset.Y == 8 && answers->ScrollOffset.Y == 0);
    press(Action::PrevTab);
    assert(text->ScrollOffset.Y == 0);
    press(Action::PrevTab);
    assert(text->ScrollOffset.Y == 0);
    choice_edge = 0;
    press(Action::Confirm);
    assert(choice_edge == 2 && scope.selected == 0 && !scope.quest_answer_initialized);
  }
  pas::free(quest);
  auto* settings = pas::construct_call<fCfgSettings::TfCfgSettings>(GI_MessageLoop::TMessageLoopGI_Create);
  settings->RootUiObject = pas::construct_call<GI_MessageLoop::TObjectGI>(GI_MessageLoop::TObjectGI_Create, nullptr);
  settings->RootUiObject->MessageLoop = settings; settings->ContentPanel = settings->RootUiObject;
  settings->ViewportRect = {0,0,256,160}; settings->ContentPanel->SetSize({256,160});
  auto* slider_control = pas::construct_call<GI_CountBar::TCountBarGI>(
      GI_CountBar::TCountBarGI_Create, settings->ContentPanel);
  slider_control->SetPosition({15,15}); slider_control->SetSize({90,20});
  slider_control->SetRange(25,200); slider_control->SetPositionInternal(199); slider_control->Step = 5;
  slider_control->PositionChangedCallback = pas::bind_static_method<&SettingsSliderChanged>(settings);
  {
    win32_compat::InputContextScope owner(Context::Options, settings, nullptr);
    ui::Scope scope(settings); ui::Refresh(settings);
    using controller_actions::Action;
    const auto adjust = [&](Action action, controller_messages::Edge edge) {
      assert(ui::Process(settings, controller_messages::kMessage, static_cast<unsigned>(action),
                         static_cast<int>(edge)));
    };
    assert(scope.selected == reinterpret_cast<std::uintptr_t>(slider_control));
    adjust(Action::NavigateRight, controller_messages::Edge::Pressed);
    assert(slider_control->Position == 200 && settings_slider_changes == 1);
    adjust(Action::NavigateRight, controller_messages::Edge::Repeat);
    assert(slider_control->Position == 200 && settings_slider_changes == 1);
    adjust(Action::NavigateLeft, controller_messages::Edge::Pressed);
    assert(slider_control->Position == 195 && settings_slider_changes == 2);
  }
  auto* settings_panel = pas::construct_call<GI_PanelScrollBar::TPanelScrollBarGI>(
      GI_PanelScrollBar::TPanelScrollBarGI_Create, settings->ContentPanel);
  settings_panel->ControlName = pas::WideString(u"PanelSet");
  settings_panel->SetPosition({120,10}); settings_panel->SetSize({100,48});
  settings_panel->SetVerticalScrollbarEnabled(true);
  auto* group = pas::construct_call<GI_Panel::TPanelGI>(GI_Panel::TPanelGI_Create, settings_panel);
  group->SetSize({90,180}); group->SetPositionModeW(true);
  auto* option1 = Button(group, 0, 10, 4);
  auto* option2 = Button(group, 1, 10, 65);
  auto* option3 = Button(group, 2, 10, 125);
  settings_panel->UpdateScrollRanges();
  settings->RootUiObject->UpdateAbsolutePosition(); settings->RootUiObject->UpdateSubtreeHitBounds();
  {
    win32_compat::InputContextScope owner(Context::Options, settings, nullptr);
    ui::Scope scope(settings); ui::Refresh(settings);
    scope.selected = reinterpret_cast<std::uintptr_t>(option1);
    using controller_actions::Action;
    assert(ui::NavigateSettingsList(settings, Action::NavigateDown, scope));
    assert(scope.selected == reinterpret_cast<std::uintptr_t>(option2) && settings_panel->ScrollOffset.Y > 0);
    assert(ui::NavigateSettingsList(settings, Action::NavigateDown, scope));
    assert(scope.selected == reinterpret_cast<std::uintptr_t>(option3));
    assert(ui::NavigateSettingsList(settings, Action::NavigateUp, scope));
    assert(scope.selected == reinterpret_cast<std::uintptr_t>(option2));
  }
  pas::free(settings);
  auto* save = pas::construct_call<fSaveManager::TfSaveManager>(GI_MessageLoop::TMessageLoopGI_Create);
  save->SelectedSlot = -1;
  save->RootUiObject = pas::construct_call<GI_MessageLoop::TObjectGI>(GI_MessageLoop::TObjectGI_Create, nullptr);
  save->RootUiObject->MessageLoop = save; save->ContentPanel = save->RootUiObject;
  save->ViewportRect = {0,0,256,160}; save->RootUiObject->SetSize({256,160});
  auto* panel = pas::construct_call<GI_PanelScrollBar::TPanelScrollBarGI>(
      GI_PanelScrollBar::TPanelScrollBarGI_Create, save->ContentPanel);
  panel->ControlName = pas::WideString(u"PanelSlot");
  panel->SetSize({130,48}); panel->SetVerticalScrollbarEnabled(true);
  auto* slot = pas::construct_call<GI_MessageLoop::TObjectGI>(GI_MessageLoop::TObjectGI_Create, panel);
  slot->MessageLoop = save; slot->UserValue = 5;
  slot->SetSize({104,20}); slot->SetPositionModeW(true);
  slot->LeftButtonDownCallback = pas::bind_static_method<&SlotSelect>(save);
  auto* edit = pas::construct_call<GI_Edit::TEditGI>(GI_Edit::TEditGI_Create, slot);
  edit->MessageLoop = save; edit->MaxLength = 55; edit->SetSize({80,18});
  ui::Activate(edit);
  assert(slots_selected == 1 && save->SelectedSlot == 5 && save->FocusedControl == edit);
  edit->SetText(pas::WideString(u"Draft Ёж"));
  ui::Activate(edit);
  assert(slots_selected == 1 && edit->Text == u"Draft Ёж"); // Reopening OSK must not refresh away an unsaved name.
  auto make_slot = [&](int top) {
    auto* row = pas::construct_call<GI_MessageLoop::TObjectGI>(GI_MessageLoop::TObjectGI_Create, panel);
    row->SetPosition({0,top}); row->SetSize({104,20}); row->SetPositionModeW(true);
    row->LeftButtonDownCallback = pas::bind_static_method<&SlotSelect>(save);
    return row;
  };
  make_slot(28)->SetActive(false);
  const auto* last_slot = make_slot(70);
  panel->UpdateScrollRanges();
  save->RootUiObject->UpdateAbsolutePosition(); save->RootUiObject->UpdateSubtreeHitBounds();
  {
    win32_compat::InputContextScope owner(Context::SaveLoad, save, nullptr);
    ui::Scope scope(save); ui::Refresh(save);
    const auto edit_id = reinterpret_cast<std::uintptr_t>(edit);
    const auto last_id = reinterpret_cast<std::uintptr_t>(last_slot);
    assert(controller_focus::Find(scope.graph, edit_id));
    assert(!controller_focus::Find(scope.graph, last_id));
    scope.selected = edit_id;
    const auto move = [&](controller_actions::Action action) {
      assert(ui::Process(save, controller_messages::kMessage, static_cast<unsigned>(action),
                         static_cast<int>(controller_messages::Edge::Pressed)));
    };
    move(controller_actions::Action::NavigateDown);
    assert(scope.selected == last_id && panel->ScrollOffset.Y > 0);
    assert(!controller_focus::Find(scope.graph, edit_id));
    move(controller_actions::Action::NavigateUp);
    assert(scope.selected == reinterpret_cast<std::uintptr_t>(slot) && panel->ScrollOffset.Y == 0);
    assert(slots_selected == 1 && edit->Text == u"Draft Ёж");
  }
  pas::free(save);
  auto* selector = pas::construct_call<fLoadQuest::TfLoadQuest>(GI_MessageLoop::TMessageLoopGI_Create);
  selector->RootUiObject = pas::construct_call<GI_MessageLoop::TObjectGI>(GI_MessageLoop::TObjectGI_Create, nullptr);
  selector->RootUiObject->MessageLoop = selector; selector->ContentPanel = selector->RootUiObject;
  selector->ViewportRect = {0,0,256,160}; selector->ContentPanel->SetSize({256,160});
  selector->Entries.set_length(3);
  selector->AccessLevel = 1;
  selector->Entries[0].RequiredAccess = 1;
  selector->Entries[1].RequiredAccess = 2;
  selector->Entries[2].RequiredAccess = 1;
  auto* quest_list = pas::construct_call<GI_PanelScrollBar::TPanelScrollBarGI>(
      GI_PanelScrollBar::TPanelScrollBarGI_Create, selector->ContentPanel);
  quest_list->SetName(pas::WideString(u"PanelSlot")); quest_list->SetSize({128,50});
  quest_list->SetVerticalScrollbarEnabled(true);
  const auto quest_row = [&](int index, int top) {
    auto* row = pas::construct_call<GI_MessageLoop::TObjectGI>(GI_MessageLoop::TObjectGI_Create, quest_list);
    row->SetPosition({0,top}); row->SetSize({95,20}); row->SetPositionModeW(true);
    row->UserValue = index;
    row->LeftButtonDownCallback = pas::bind_static_method<&ContextClick>(selector);
    return reinterpret_cast<std::uintptr_t>(row);
  };
  const auto unlocked = quest_row(0,0);
  const auto locked = quest_row(1,24);
  const auto below = quest_row(2,70);
  quest_list->UpdateScrollRanges();
  selector->RootUiObject->UpdateAbsolutePosition(); selector->RootUiObject->UpdateSubtreeHitBounds();
  {
    win32_compat::InputContextScope owner(Context::MainMenu, selector, nullptr);
    ui::Scope scope(selector); ui::Refresh(selector);
    assert(scope.selected == unlocked);
    assert(!controller_focus::Find(scope.graph, locked));
    assert(!controller_focus::Find(scope.graph, below));
    assert(ui::Process(selector, controller_messages::kMessage, static_cast<unsigned>(controller_actions::Action::NavigateDown),
                        static_cast<int>(controller_messages::Edge::Pressed)));
    assert(scope.selected == below && quest_list->ScrollOffset.Y > 0);
  }
  pas::free(selector);
  auto* ship = pas::construct_call<fShip2::TfShip2>(GI_MessageLoop::TMessageLoopGI_Create);
  ship->RootUiObject = pas::construct_call<GI_MessageLoop::TObjectGI>(GI_MessageLoop::TObjectGI_Create, nullptr);
  ship->RootUiObject->MessageLoop = ship;
  ship->ContentPanel = ship->RootUiObject;
  ship->ViewportRect = {0, 0, 256, 160};
  ship->RootUiObject->SetSize({256, 160});
  auto* artefact = pas::construct_call<GI_Zone::TZoneGI>(GI_Zone::TZoneGI_Create, ship->RootUiObject);
  artefact->SetName(pas::WideString(u"Art0z"));
  artefact->SetPosition({15, 20});
  artefact->SetSize({40, 20});
  artefact->ZoneMouseDownCallback = pas::bind_static_method<&InventoryActivate>(ship);
  auto* hold_slot = pas::construct_call<GI_Zone::TZoneGI>(GI_Zone::TZoneGI_Create, ship->RootUiObject);
  hold_slot->SetName(pas::WideString(u"S_0z"));
  hold_slot->SetPosition({85, 20});
  hold_slot->SetSize({40, 20});
  hold_slot->ZoneMouseDownCallback = pas::bind_static_method<&InventoryActivate>(ship);
  ship->RootUiObject->UpdateAbsolutePosition();
  ship->RootUiObject->UpdateSubtreeHitBounds();
  {
    ui::Scope scope(ship);
    ui::Refresh(ship);
    const auto artefact_id = reinterpret_cast<std::uintptr_t>(artefact);
    const auto hold_id = reinterpret_cast<std::uintptr_t>(hold_slot);
    assert(scope.selected == artefact_id && !controller_focus::Find(scope.graph, hold_id));
    const auto press = [&](controller_actions::Action action) {
      assert(ui::Process(ship, controller_messages::kMessage, static_cast<unsigned>(action),
                         static_cast<int>(controller_messages::Edge::Pressed)));
    };
    press(controller_actions::Action::Confirm);
    assert(inventory_activations == 1);
    ship->SelectedHoldKind = fShip2::phkArtefact;
    press(controller_actions::Action::NavigateRight);
    assert(scope.selected == hold_id);
    press(controller_actions::Action::Confirm);
    assert(inventory_activations == 2);
    hold_slot->SetActive(false);
    ui::Refresh(ship);
    assert(scope.selected == artefact_id && !controller_focus::Find(scope.graph, hold_id));
  }
  ship->SelectedHoldKind = fShip2::phkEmpty;
  pas::free(ship);
  auto* goods = pas::construct_call<fGoodsShop2::TfGoodsShop2>(GI_MessageLoop::TMessageLoopGI_Create);
  goods->RootUiObject = pas::construct_call<GI_MessageLoop::TObjectGI>(GI_MessageLoop::TObjectGI_Create, nullptr);
  goods->RootUiObject->MessageLoop = goods;
  auto* trade_row = Button(goods->RootUiObject, 0, 10, 10);
  trade_row->MessageLoop = goods;
  trade_row->UpCallback = {};
  trade_row->ControlName = pas::WideString(u"Tov0");
  assert(ui::Callable(trade_row) && ui::GoodsRow(trade_row) == goods);
  trade_row->Disabled = true;
  assert(!ui::Callable(trade_row));
  trade_row->Disabled = false;
  trade_row->ControlName = pas::WideString(u"Tov8");
  assert(!ui::Callable(trade_row));
  trade_row->ControlName = pas::WideString(u"Tov10");
  assert(ui::Callable(trade_row));
  trade_row->UpCallback = pas::bind_static_method<&Click>(goods);
  const auto previous_clicks = clicked[0];
  assert(!ui::GoodsRow(trade_row));
  ui::Activate(trade_row);
  assert(clicked[0] == previous_clicks + 1); // Preserve a fork/custom callback.
  pas::free(goods);
  auto* quantity = pas::construct_call<fCount2::TfCount2>(GI_MessageLoop::TMessageLoopGI_Create);
  quantity->RootUiObject = pas::construct_call<GI_MessageLoop::TObjectGI>(GI_MessageLoop::TObjectGI_Create, nullptr);
  quantity->RootUiObject->MessageLoop = quantity; quantity->ContentPanel = quantity->RootUiObject;
  quantity->ViewportRect = {0,0,256,160}; quantity->RootUiObject->SetSize({256,160});
  auto* close = Button(quantity->RootUiObject, 0, 10, 100); close->ControlName = pas::WideString(u"Close");
  auto* accept = Button(quantity->RootUiObject, 1, 80, 100); accept->ControlName = pas::WideString(u"Ok");
  auto* slider = pas::construct_call<GI_MessageLoop::TObjectGI>(GI_MessageLoop::TObjectGI_Create, quantity->RootUiObject);
  slider->MessageLoop = quantity; slider->ControlName = pas::WideString(u"PanelBar");
  slider->LeftButtonDownCallback = pas::bind_static_method<&ContextClick>(quantity);
  slider->SetPosition({10,50}); slider->SetSize({100,20});
  assert(!ui::Callable(slider));
  quantity->RootUiObject->UpdateAbsolutePosition(); quantity->RootUiObject->UpdateSubtreeHitBounds();
  {
    ui::Scope scope(quantity); ui::Refresh(quantity);
    assert(ui::active->selected == reinterpret_cast<std::uintptr_t>(accept));
  }
  pas::free(quantity);
  renderer_platform::ShutdownSoftwareRenderer();
  std::puts("PASS real native buttons via injected pad, focus frame, disabled/hidden exclusion, no held/replay click, cursor fallback, focus restoration and settings write refusal");
}
