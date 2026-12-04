// SPDX-License-Identifier: GPL-2.0-or-later
#include "windows_battle_loop.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// The engine's legacy public header spells its opaque void* differently from
// the SDK in this translation unit. Keep the two aliases separate.
#define HWND MatrixGameBorrowedWindow
#define HINSTANCE MatrixGameBorrowedInstance
#include "3g.hpp"
#include "applet_engine_events.hpp"
#include "hostview_sdl.hpp"
#include "host_pad_mailbox.hpp"
#include "native_battle_pad.hpp"
#include "native_camera_motion.hpp"
#include "native_input_engine.hpp"
#include "native_loop.hpp"
#include "native_touch_gesture.hpp"
#include "native_ui_target.hpp"
#include "robot_turn_sensitivity.hpp"
#include "MatrixSide.hpp"
#include "MatrixRobot.hpp"
#include "MatrixObjectBuilding.hpp"
#include "MatrixObjectCannon.hpp"
#include "Logic/MatrixAIGroup.h"
#include "Interface/CInterface.h"
#include "StringConstants.hpp"
#include "input.hpp"
#undef HINSTANCE
#undef HWND
#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <thread>
#include <vector>

void DrawOriginalWindowsFrame(void (*)());

namespace srhd_awa::hostview {
namespace {
namespace platform = srhd_awa::platform;
namespace sdl = platform::hostview_sdl;
namespace turn = platform::robot_turn;
namespace matrix = srhd_awa::matrixgame;
namespace input = matrix::native_input;
namespace loop = matrix::native_loop;
using platform::input_platform::RawInput;

bool key_held(SDL_Scancode code) {
    const auto key = input::HidKeyToVirtual(unsigned(code));
    return key && (GetAsyncKeyState(key) & 0x8000);
}

input::BattlePadContext context() {
    auto* side = g_MatrixMap ? g_MatrixMap->GetPlayerSide() : nullptr;
    return input::ResolveBattlePadContext(input::CurrentUiTarget() != nullptr, g_MatrixMap,
                                         side && side->IsRobotMode());
}

CMatrixMapStatic* selected_object(CMatrixSideUnit* side) {
    if (!side) return nullptr;
    if (side->IsRobotMode()) return side->GetArcadedObject();
    if (side->m_CurrSel == BASE_SELECTED || side->m_CurrSel == BUILDING_SELECTED)
        return side->m_ActiveObject;
    auto* group = side->GetCurGroup();
    return group && group->GetObjectsCnt() ? group->GetObjectByN(0) : nullptr;
}

const SMatrixPlayerGroup* selected_robot_order(const CMatrixSideUnit& side, CMatrixRobotAI* robot) {
    const int group = robot ? robot->GetGroupLogic() : -1;
    return group >= 0 && group < MAX_LOGIC_GROUP ? &side.m_PlayerGroup[group] : nullptr;
}

class ControllerSubsystem {
public:
    ControllerSubsystem() {
        if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0)
            throw std::runtime_error(SDL_GetError());
    }
    ~ControllerSubsystem() {
        controls.Close();
        SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
    }
    sdl::Input controls;
};

class BattleBackend final : public loop::Backend {
public:
    BattleBackend(HWND window, WindowsBattleHooks hooks) : window_(window), hooks_(hooks) {
        if (const auto* directory = std::getenv("SRHD_HOSTVIEW_MAILBOX")) mailbox_ = directory;
        if (const auto* directory = std::getenv("SRHD_HOSTVIEW_BATTLE_STATUS")) diagnostics_ = directory;
        if (diagnostics_.empty()) diagnostics_ = mailbox_;
        if (hooks_.campaign_window) controls().RequireNeutral();
        else controller_ = std::make_unique<ControllerSubsystem>();
    }

    void BeginRun() noexcept override {
        const auto now = loop::Clock::now();
        start_ = last_poll_ = now;
        if (mailbox_.empty() && GetForegroundWindow() != GetAncestor(window_, GA_ROOT))
            inactive_since_ = now;
        saved_keys_ = input::ReadEngineKeys();
        router_.Extent(g_ScreenX, g_ScreenY);
        const auto cursor = g_MatrixMap->m_Cursor.GetPos();
        router_.Warp(cursor.x, cursor.y);
        resize_view();
        if (auto* parent = GetParent(window_)) {
            RECT area{}, content{};
            if (GetClientRect(parent, &area) && GetWindowRect(window_, &content)) {
                POINT origin{content.left, content.top};
                if (ScreenToClient(parent, &origin))
                    std::printf("HOSTVIEW_BATTLE_VIEW %ld %ld %ld %ld %ld %ld\n",
                                area.right, area.bottom, origin.x, origin.y,
                                content.right - content.left, content.bottom - content.top);
            }
        }
    }

    void EndRun(bool) noexcept override {
        router_.Reset();
        turn::axis = 0.f;
        input::camera_motion::Reset();
        input::RestoreEngineKeys(saved_keys_);
        const auto wall_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            loop::Clock::now() - start_).count();
        std::printf("HOSTVIEW_BATTLE rendered_frames=%llu elapsed_ms=%lld\n",
                    static_cast<unsigned long long>(rendered_), static_cast<long long>(wall_ms));
        if (std::getenv("SRHD_HOSTVIEW_RECORD_RAW")) {
            const auto recording_end = std::chrono::duration_cast<std::chrono::milliseconds>(
                loop::Clock::now().time_since_epoch()).count();
            std::printf("HOSTVIEW_BATTLE recording_end_ms=%lld\n", static_cast<long long>(recording_end));
        }
    }

    void Pump() override {
        const auto now = loop::Clock::now();
        if (now >= next_stop_check_) {
            next_stop_check_ = now + std::chrono::milliseconds(100);
            if (const auto* stop = std::getenv("SRHD_HOSTVIEW_STOP"); stop && std::filesystem::exists(stop)) {
                events_.Exit();
                return;
            }
        }
        if (hooks_.campaign_window) {
            SDL_Event event{};
            while (SDL_PollEvent(&event)) {
                if (event.type == SDL_QUIT || (event.type == SDL_WINDOWEVENT &&
                    event.window.event == SDL_WINDOWEVENT_CLOSE)) {
                    if (const char* stop = std::getenv("SRHD_HOSTVIEW_STOP"))
                        std::ofstream(stop).close();
                    events_.Exit();
                    return;
                }
                controls().Event(event);
            }
            resize_view();
        } else {
          SDL_GameControllerUpdate();
          SDL_FlushEvents(SDL_JOYAXISMOTION, SDL_CONTROLLERDEVICEREMAPPED);
          MSG message{};
          while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT || message.message == WM_CLOSE) {
                events_.Exit();
                return;
            }
            // These inputs are sampled below and dispatched through the console route.
            if ((message.message >= WM_KEYFIRST && message.message <= WM_KEYLAST) ||
                (message.message >= WM_MOUSEFIRST && message.message <= WM_MOUSELAST)) continue;
            TranslateMessage(&message);
            DispatchMessageW(&message);
          }
        }
        const auto elapsed = std::min(100.f, std::chrono::duration<float, std::milli>(now - last_poll_).count());
        last_poll_ = now;
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - start_).count();
        const bool script = !mailbox_.empty();
        const bool active = script || (GetForegroundWindow() == GetAncestor(window_, GA_ROOT) &&
                                       !IsIconic(GetAncestor(window_, GA_ROOT)));
        if (router_.Active() != active) {
            if (active && inactive_since_ != loop::Clock::time_point{}) {
                inactive_total_ += now - inactive_since_;
                inactive_since_ = {};
            } else if (!active) {
                inactive_since_ = now;
            }
            controls().RequireNeutral();
            touch_.Cancel();
            touching_ = false;
            wait_mouse_release_ = true;
            pad_ = {};
            zoom_.Reset();
            turn::axis = 0.f;
            input::camera_motion::Reset();
            router_.Focus(active);
        }
        if (bool(g_Flags & GFLAG_APPACTIVE) != active) events_.FocusChanged(active);
        auto raw = script ? scripted_raw_ : controls().ReadPhysical(
            active, [this](SDL_Scancode code) {
                return hooks_.campaign_window ? SDL_GetKeyboardState(nullptr)[code] != 0 : key_held(code);
            }, [](const RawInput& value) {
                return platform::stick_axis::OutsideDeadzone(value.stick_x, value.stick_y, input::PointerDeadzone) ||
                       input::RobotAimDisplaced({value.right_stick_x, value.right_stick_y});
            });
        if (!active || (g_MatrixMap->m_Flags & MMFLAG_TRANSITION)) return;
        if (!ready_) {
            std::puts("HOSTVIEW_BATTLE ready");
            ready_ = true;
        }
        const auto capture_key = !script && key_held(SDL_SCANCODE_F12);
        capture_requested_ |= capture_key && !capture_held_;
        capture_held_ = capture_key;
        router_.Extent(g_ScreenX, g_ScreenY);
        std::uint64_t revision{}, sequence{};
        if (script && hooks_.read_scenario) {
            raw = hooks_.read_scenario(revision, sequence);
        } else if (script) {
            if (!pending_ack_) pending_ack_ = mailbox::Read(mailbox_, last_sequence_);
            if (pending_ack_) raw = scripted_raw_ = pending_ack_->raw;
        }
        if (!diagnostics_.empty()) {
            std::error_code error;
            if (std::filesystem::remove(diagnostics_ / "frame-request", error)) capture_requested_ = true;
        }
        poll_pad(raw, elapsed, ms);
        if (!script) poll_pointer(raw);
        apply_touch(raw, ms);
        update_camera();
        sdl::Record(raw);
        router_.Repeat(ms);
        if (!diagnostics_.empty()) {
            if (pending_ack_ || now >= next_checkpoint_) {
                checkpoint(raw, sequence);
                next_checkpoint_ = now + std::chrono::milliseconds(125);
            }
        }
        if (hooks_.acknowledge_scenario && revision) hooks_.acknowledge_scenario(revision);
        if (script && !hooks_.read_scenario) {
            if (pending_ack_ && mailbox::Acknowledge(mailbox_, *pending_ack_)) {
                last_sequence_ = pending_ack_->sequence;
                pending_ack_.reset();
            }
        }
    }

    void Idle() override { std::this_thread::sleep_for(std::chrono::milliseconds(8)); }

    loop::Clock::time_point Now() override {
        const auto now = inactive_since_ == loop::Clock::time_point{} ? loop::Clock::now() : inactive_since_;
        // The original loop converts each elapsed delta to integral
        // milliseconds. Use a millisecond clock boundary to retain
        // sub-millisecond remainders across draws skipped by the cap.
        return std::chrono::time_point_cast<std::chrono::milliseconds>(now - inactive_total_);
    }

    void Draw(CForm& form) override {
        const auto now = loop::Clock::now();
        const auto limit = sdl::PresentationLimit();
        if (limit && now < next_frame_) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            return;
        }
        if (limit) next_frame_ = now + std::chrono::microseconds(1'000'000 / limit);
        if (last_draw_ != loop::Clock::time_point{}) {
            frame_ms_ = int(std::chrono::duration_cast<std::chrono::milliseconds>(now - last_draw_).count());
        }
        last_draw_ = now;
        if (capture_requested_ && hooks_.capture_frame && !(g_MatrixMap->m_Flags & MMFLAG_TRANSITION)) {
            const auto before = hooks_.frame_count();
            DrawOriginalWindowsFrame(hooks_.capture_frame);
            if (hooks_.frame_count() != before) {
                const auto view = g_MatrixMap->m_Camera.GetXYStrategy();
                auto* side = g_MatrixMap->GetPlayerSide();
                auto* selected = selected_object(side);
                const auto position = selected ? selected->GetGeoCenter() : D3DXVECTOR3(0, 0, 0);
                const auto* order = side ? selected_robot_order(*side,
                    selected && selected->IsLiveRobot() ? selected->AsRobot() : nullptr) : nullptr;
                std::printf("HOSTVIEW_BATTLE_CAPTURE %llu %d %.3f %.3f %d %u %d %.3f %.3f %d\n",
                            static_cast<unsigned long long>(rendered_ + 1), static_cast<int>(context()),
                            double(view.x), double(view.y), side ? int(side->m_CurrSel) : -1, buttons_,
                            selected ? int(selected->GetObjectType()) : -1, double(position.x), double(position.y),
                            order ? int(order->Order()) : -1);
                capture_requested_ = false;
            }
        } else {
            form.Draw();
        }
        ++rendered_;
    }

private:
    sdl::Input& controls() const {
        return hooks_.campaign_window ? sdl::input : controller_->controls;
    }

    void resize_view() const {
        auto* parent = GetParent(window_);
        if (!parent) return;
        if (!hooks_.campaign_window) {
            SendMessageW(parent, WM_SIZE, 0, 0);
            return;
        }
        RECT area{};
        if (!GetClientRect(parent, &area)) return;
        const auto view = sdl::Viewport(area.right, area.bottom, g_ScreenX, g_ScreenY);
        if (!view.w || !view.h) return;
        RECT current{};
        if (!GetWindowRect(window_, &current)) return;
        POINT origin{current.left, current.top};
        if (!ScreenToClient(parent, &origin)) return;
        if (origin.x != view.x || origin.y != view.y || current.right - current.left != view.w ||
            current.bottom - current.top != view.h) {
            SetWindowPos(window_, nullptr, view.x, view.y, view.w, view.h,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    CPoint project_target(const D3DXVECTOR3& target) const {
        D3DXMATRIX world;
        D3DXMatrixIdentity(&world);
        const auto pixel = g_MatrixMap->m_Camera.Project(target, world);
        if (!(pixel.x >= 0 && pixel.x < g_ScreenX && pixel.y >= 0 && pixel.y < g_ScreenY))
            return {-1, -1};
        return {int(pixel.x * 1280 / g_ScreenX), int(pixel.y * 720 / g_ScreenY)};
    }

    CPoint visible_object_target(CMatrixMapStatic& object) const {
        const auto center = project_target(object.GetGeoCenter());
        if (center.x < 0) return center;
        auto& camera = g_MatrixMap->m_Camera;
        const auto origin = camera.GetFrustumCenter();
        for (int dy : {0, -6, 6}) {
            for (int dx : {0, -6, 6}) {
                const int x = center.x * g_ScreenX / 1280 + dx;
                const int y = center.y * g_ScreenY / 720 + dy;
                if (x < 0 || y < 0 || x >= g_ScreenX || y >= g_ScreenY) continue;
                D3DXVECTOR3 direction, hit;
                camera.CalcPickVector(CPoint(x, y), direction);
                if (g_MatrixMap->Trace(&hit, origin, origin + direction * 10000.f, TRACE_ALL, nullptr) == &object)
                    return {(x * 1280 + g_ScreenX - 1) / g_ScreenX, (y * 720 + g_ScreenY - 1) / g_ScreenY};
            }
        }
        return {-1, -1};
    }

    CPoint control_target(std::wstring_view name) const {
        if (!g_IFaceList) return {-1, -1};
        for (auto* ui = g_IFaceList->m_First; ui; ui = ui->m_NextInterface) {
            if (!ui->GetAlpha()) continue;
            for (auto* item = ui->m_FirstElement; item; item = item->m_NextElement) {
                if (!item->GetVisibility() || item->m_strName != name || item->GetState() == IFACE_DISABLED)
                    continue;
                const auto& geom = item->m_StateImages[item->GetState()].m_Geom;
                const CPoint pixel(int((geom[0].p.x + geom[3].p.x) * .5f),
                                   int((geom[0].p.y + geom[3].p.y) * .5f));
                if (pixel.x >= 0 && pixel.x < g_ScreenX && pixel.y >= 0 && pixel.y < g_ScreenY &&
                    item->ElementCatch(pixel) && item->ElementAlpha(pixel))
                    return {pixel.x * 1280 / g_ScreenX, pixel.y * 720 / g_ScreenY};
            }
        }
        return {-1, -1};
    }

    CPoint minimap_target(const D3DXVECTOR3& world) const {
        D3DXVECTOR2 pixel;
        g_MatrixMap->m_Minimap.World2Map(pixel, {world.x, world.y});
        if (!(pixel.x >= 0 && pixel.x < g_ScreenX && pixel.y >= 0 && pixel.y < g_ScreenY))
            return {-1, -1};
        return {int(pixel.x * 1280 / g_ScreenX), int(pixel.y * 720 / g_ScreenY)};
    }

    void checkpoint(const RawInput& raw, std::uint64_t sequence) const {
        auto* side = g_MatrixMap->GetPlayerSide();
        auto* group = side ? side->GetCurGroup() : nullptr;
        const auto camera = g_MatrixMap->m_Camera.GetXYStrategy();
        CPoint turret_owner{-1, -1}, turret_focus{-1, -1}, turret_place{-1, -1};
        CPoint unselected_robot{-1, -1}, hostile{-1, -1}, base{-1, -1}, base_focus{-1, -1};
        CPoint hostile_base_focus{-1, -1};
        int queues = 0, turrets = 0, resources = 0, free_turret_places = 0;
        std::vector<int> occupied_places;
        for (auto* object = CMatrixMapStatic::GetFirstLogic(); object; object = object->GetNextLogic()) {
            if (object->IsLiveCannon()) occupied_places.push_back(object->AsCannon()->m_Place);
            if (!object->IsLiveBuilding()) continue;
            for (auto* item = object->AsBuilding()->m_BS.GetTopItem(); item; item = item->m_NextStackItem)
                if (item->IsCannon()) occupied_places.push_back(item->AsCannon()->m_Place);
        }
        for (auto* object = CMatrixMapStatic::GetFirstLogic(); object; object = object->GetNextLogic()) {
            if (object->GetSide() == PLAYER_SIDE && object->IsLiveRobot() &&
                unselected_robot.x < 0 && !object->AsRobot()->GetBase() &&
                (!group || !group->FindObject(object))) {
                unselected_robot = visible_object_target(*object);
            }
            if (object->GetSide() > 0 && object->GetSide() != PLAYER_SIDE && object->IsLive()) {
                if (hostile.x < 0) hostile = visible_object_target(*object);
                if (hostile_base_focus.x < 0 && object->IsBase()) {
                    hostile_base_focus = minimap_target(object->GetGeoCenter());
                }
            }
            if (object->GetSide() != PLAYER_SIDE || !object->IsLiveBuilding()) continue;
            auto* building = object->AsBuilding();
            if (object->IsBase()) {
                queues += building->m_BS.GetItemsCnt();
                if (base.x < 0) base = visible_object_target(*building);
                if (base_focus.x < 0) base_focus = minimap_target(building->GetGeoCenter());
            }
            turrets += building->m_TurretsHave;
            if (building->HaveMaxTurrets() || building->m_BS.IsMaxItems()) continue;
            // The original GetPlacesForTurrets uses mutable navigation scratch space.
            // Observe the authored slots and current occupants without touching that space.
            for (int index = 0; index < building->m_TurretsPlacesCnt; ++index) {
                const auto& coord = building->m_TurretsPlaces[index].m_Coord;
                const int place = g_MatrixMap->m_RN.FindInPL(coord);
                if (place < 0 || std::find(occupied_places.begin(), occupied_places.end(), place) != occupied_places.end())
                    continue;
                ++free_turret_places;
                if (turret_owner.x < 0) turret_owner = visible_object_target(*building);
                if (turret_focus.x < 0) turret_focus = minimap_target(building->GetGeoCenter());
                if (turret_place.x < 0 && side && side->m_CurrentAction == BUILDING_TURRET &&
                    side->m_CannonForBuild.m_ParentBuilding == building) {
                    const float x = coord.x * GLOBAL_SCALE_MOVE;
                    const float y = coord.y * GLOBAL_SCALE_MOVE;
                    turret_place = project_target({x, y, g_MatrixMap->GetZInterpolatedLand(x, y)});
                }
            }
        }
        if (side) for (int type = 0; type < MAX_RESOURCES; ++type)
            resources += side->GetResourcesAmount(static_cast<ERes>(type));
        auto* object = selected_object(side);
        auto* robot = object && object->IsLiveRobot() ? object->AsRobot() : nullptr;
        const auto* ordered_group = side ? selected_robot_order(*side, robot) : nullptr;
        const int order = ordered_group ? int(ordered_group->Order()) : -1;
        CPoint aim{-1, -1};
        int weapon_type = -1;
        if (robot && side->IsRobotMode()) {
            auto target = robot->GetGeoCenter() + robot->m_Forward * 150.f;
            for (int index = 0; index < MAX_WEAPON_CNT; ++index) {
                const auto& weapon = robot->GetWeapon(index);
                if (!weapon.IsEffectPresent() || !weapon.m_Unit || !weapon.m_Unit->m_Graph) continue;
                weapon_type = int(weapon.GetWeaponType());
                const auto* mount = weapon.m_Unit->m_Graph->GetMatrixById(1);
                if (mount) {
                    const auto barrel = *mount * weapon.m_Unit->m_Matrix;
                    target = {barrel._41 + barrel._21 * 120.f, barrel._42 + barrel._22 * 120.f,
                              barrel._43 + barrel._23 * 120.f};
                }
                break;
            }
            target.z = g_MatrixMap->GetZInterpolatedLand(target.x, target.y);
            aim = project_target(target);
        }
        const auto turret_menu = control_target(IF_BUILD_CA);
        const auto turret_type = control_target(IF_BUILD_TUR1);
        const auto attack = control_target(IF_ORDER_FIRE);
        const auto robot_menu = control_target(IF_BUILD_RO);
        const auto quantity_up = control_target(IF_BASE_UP);
        const auto robot_build = control_target(IF_BASE_CONST_BUILD);
        const auto surrender = control_target(IF_HINTS_SURRENDER);
        const auto exit = control_target(IF_HINTS_EXIT);
        const auto* dialog = g_MatrixMap->m_DialogModeName;
        const bool statistics = dialog && (std::wcscmp(dialog, TEMPLATE_DIALOG_STATISTICS) == 0 ||
                                           std::wcscmp(dialog, TEMPLATE_DIALOG_STATISTICS_D) == 0);
        const bool victory = dialog && std::wcscmp(dialog, TEMPLATE_DIALOG_WIN) == 0;
        const bool defeat = dialog && std::wcscmp(dialog, TEMPLATE_DIALOG_LOOSE) == 0;
        const auto memory = mailbox_.empty() && hooks_.working_set_kib ? hooks_.working_set_kib() : std::size_t{};
        std::printf("HOSTVIEW_BATTLE_STATE {\"input_sequence\":%llu,\"statistics\":%s,"
                    "\"victory\":%s,\"defeat\":%s,"
                    "\"mode\":%d,\"selection\":%d,\"selected_robots\":%d,"
                    "\"paused\":%s,\"time\":%d,\"camera_x\":%d,\"camera_y\":%d,"
                    "\"robots\":%d,\"construction_queue\":%d,\"turrets\":%d,\"resources\":%d,"
                    "\"order\":%d,\"ordered_robots\":%d,\"robot_x\":%d,\"robot_y\":%d,\"robot_heading_x\":%d,"
                    "\"robot_mobile\":%s,"
                    "\"pointer_x\":%d,\"pointer_y\":%d,\"weapon_heat\":%d,\"frames\":%llu,"
                    "\"frame_ms\":%d,\"working_set_kib\":%zu,\"controller\":%s,"
                    "\"left_x\":%d,\"left_y\":%d,\"right_x\":%d,\"right_y\":%d,"
                    "\"fire_pressed\":%s,\"fire_order\":%s,\"weapon_fired\":%s,\"turrets_built\":%d,\"weapon_type\":%d,"
                    "\"robots_destroyed\":%d,\"turrets_destroyed\":%d,\"buildings_destroyed\":%d,"
                    "\"free_turret_places\":%d,"
                    "\"trace_x\":%d,\"trace_y\":%d,"
                    "\"targets\":{\"aim\":[%d,%d],\"turret_owner\":[%d,%d],\"turret_menu\":[%d,%d],"
                    "\"turret_type\":[%d,%d],\"turret_place\":[%d,%d],\"unselected_robot\":[%d,%d],"
                    "\"attack\":[%d,%d],\"hostile\":[%d,%d],\"turret_focus\":[%d,%d],"
                    "\"hostile_base_focus\":[%d,%d],"
                    "\"base\":[%d,%d],\"base_focus\":[%d,%d],\"robot_menu\":[%d,%d],"
                    "\"quantity_up\":[%d,%d],\"robot_build\":[%d,%d],"
                    "\"surrender\":[%d,%d],\"exit\":[%d,%d]}}\n",
                    static_cast<unsigned long long>(sequence), statistics ? "true" : "false",
                    victory ? "true" : "false", defeat ? "true" : "false",
                    static_cast<int>(context()), side ? int(side->m_CurrSel) : -1,
                    group ? group->GetRobotsCnt() : 0, g_MatrixMap->IsPaused() ? "true" : "false",
                    g_MatrixMap->GetTime(), int(camera.x), int(camera.y), side ? side->GetRobotsCnt() : 0,
                    queues, turrets, resources, order, ordered_group ? ordered_group->m_RobotCnt : 0,
                    robot ? int(robot->m_PosX) : 0,
                    robot ? int(robot->m_PosY) : 0, robot ? int(robot->m_Forward.x * 1000.f) : 0,
                    robot && !robot->GetBase() ? "true" : "false",
                    router_.X(), router_.Y(), weapon_heat_, static_cast<unsigned long long>(rendered_),
                    frame_ms_, memory, controls().ControllerConnected() ? "true" : "false",
                    raw.stick_x, raw.stick_y, raw.right_stick_x, raw.right_stick_y,
                    Input::isKeyPressed(KA_FIRE) ? "true" : "false",
                    robot && robot->FindOrderLikeThat(ROT_FIRE) ? "true" : "false",
                    weapon_fired_ ? "true" : "false", side ? side->GetStatValue(STAT_TURRET_BUILD) : 0, weapon_type,
                    side ? side->GetStatValue(STAT_ROBOT_KILL) : 0,
                    side ? side->GetStatValue(STAT_TURRET_KILL) : 0,
                    side ? side->GetStatValue(STAT_BUILDING_KILL) : 0,
                    free_turret_places,
                    int(g_MatrixMap->m_TraceStopPos.x), int(g_MatrixMap->m_TraceStopPos.y), aim.x, aim.y,
                    turret_owner.x, turret_owner.y, turret_menu.x, turret_menu.y,
                    turret_type.x, turret_type.y, turret_place.x, turret_place.y,
                    unselected_robot.x, unselected_robot.y, attack.x, attack.y, hostile.x, hostile.y,
                    turret_focus.x, turret_focus.y, hostile_base_focus.x, hostile_base_focus.y,
                    base.x, base.y, base_focus.x, base_focus.y,
                    robot_menu.x, robot_menu.y, quantity_up.x, quantity_up.y, robot_build.x, robot_build.y,
                    surrender.x, surrender.y, exit.x, exit.y);
        if (hooks_.campaign_window) std::fflush(stdout);
    }

    void poll_pad(const RawInput& raw, float elapsed, std::uint64_t ms) {
        const auto before = context();
        const auto direct = before == input::BattlePadContext::DirectRobot;
        const bool paused = g_MatrixMap->IsPaused();
        const auto held = sdl::ButtonMask(raw);
        buttons_ = held;
        const bool left_moved = platform::stick_axis::OutsideDeadzone(raw.stick_x, raw.stick_y,
                                                                    input::PointerDeadzone);
        const bool right_moved = input::RobotAimDisplaced({raw.right_stick_x, raw.right_stick_y});
        if (!last_paused_ && hooks_.campaign_window) pad_.BlockHeld(held, left_moved, right_moved);
        if (last_paused_ && *last_paused_ != paused) pad_.BlockHeld(held, left_moved, right_moved);
        const auto accepted = pad_.Filter(before, held, left_moved, right_moved);
        const auto down = [buttons = accepted.buttons](unsigned bit) { return bool(buttons & (1u << bit)); };
        const auto left = accepted.left_allowed ? input::StickPoint{raw.stick_x, raw.stick_y} : input::StickPoint{};
        const auto right = accepted.right_allowed ? input::StickPoint{raw.right_stick_x, raw.right_stick_y}
                                                  : input::StickPoint{};
        camera_stick_ = right;
        camera_buttons_ = {down(4), down(5), down(2), down(3)};
        const auto sticks = input::MapBattleSticks(left, right, direct);
        const bool swap = hooks_.campaign_window && platform::controller_profiles::Get().swap_confirm_cancel;
        auto sample = input::MapBattlePad({.a=down(swap ? 1 : 0), .b=down(swap ? 0 : 1), .x=down(8), .y=down(13),
            .plus=down(9), .minus=down(14), .l=down(11), .r=down(12), .zl=down(17), .zr=down(16),
            .left=down(4), .right=down(5), .up=down(2), .down=down(3)}, sticks, before, g_Config);
        turn::axis = direct ? turn::TurnFraction(left.x, platform::controller_profiles::RobotTurnSensitivity()) : 0.f;
        const auto aim = sticks.pointer;
        const auto motion = direct
            ? input::RobotAimMotion(aim, elapsed, platform::controller_profiles::RobotAimSensitivity())
            : input::AimMotion{input::PointerAxis(aim.x) * elapsed * .8f,
                               -input::PointerAxis(aim.y) * elapsed * .8f};
        if (int(pointer_x_) != router_.X() || int(pointer_y_) != router_.Y()) {
            pointer_x_ = float(router_.X());
            pointer_y_ = float(router_.Y());
        }
        if (motion.x || motion.y) {
            pointer_x_ = std::clamp(pointer_x_ + motion.x, 0.f, float(g_ScreenX - 1));
            pointer_y_ = std::clamp(pointer_y_ + motion.y, 0.f, float(g_ScreenY - 1));
            sample.point = true;
            sample.x = int(pointer_x_);
            sample.y = int(pointer_y_);
        }
        if (before == input::BattlePadContext::Battle || direct)
            sample.wheel = zoom_.Update(down(6), down(7), ms);
        router_.Feed(input::Source::Pad, sample, ms);
        const bool changed = pad_.Rebase(context(), held, left_moved, right_moved);
        last_paused_ = g_MatrixMap->IsPaused();
        if (*last_paused_ != paused) pad_.BlockHeld(held, left_moved, right_moved);
        if (changed || *last_paused_ != paused) {
            router_.Feed(input::Source::Pad, {}, ms);
            turn::axis = 0.f;
            zoom_.Reset();
        }
        if (direct && !mailbox_.empty()) {
            auto* object = g_MatrixMap->GetPlayerSide()->GetArcadedObject();
            if (object && object->IsLiveRobot()) {
                auto* robot = object->AsRobot();
                for (int index = 0; index < MAX_WEAPON_CNT; ++index) {
                    const auto& weapon = robot->GetWeapon(index);
                    if (!weapon.IsEffectPresent()) continue;
                    weapon_heat_ = std::max(weapon_heat_, weapon.m_Heat);
                    // The original weapon tick selects these animations after a shot.
                    // A low-heat weapon can already have cooled in the same tick.
                    if (weapon.m_Unit && weapon.m_Unit->m_Graph && robot->FindOrderLikeThat(ROT_FIRE)) {
                        auto& model = *weapon.m_Unit->m_Graph;
                        weapon_fired_ |= weapon.m_Heat > 0 ||
                                         model.IsAnim(ANIMATION_NAME_FIRE) || model.IsAnim(ANIMATION_NAME_FIRELOOP);
                    }
                }
            }
        }
    }

    void poll_pointer(RawInput& raw) {
        const bool held = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        if (!held) {
            wait_mouse_release_ = false;
            return;
        }
        if (wait_mouse_release_) return;
        RECT area{};
        POINT cursor{};
        if (!GetClientRect(window_, &area) || !GetCursorPos(&cursor) || !ScreenToClient(window_, &cursor)) return;
        const auto view = sdl::Viewport(area.right - area.left, area.bottom - area.top, g_ScreenX, g_ScreenY);
        if (!view.w || !view.h) return;
        const SDL_Point point{int(cursor.x), int(cursor.y)};
        if (!touching_ && !SDL_PointInRect(&point, &view)) {
            wait_mouse_release_ = true;
            return;
        }
        raw.touch = true;
        raw.touch_x = std::clamp(point.x - view.x, 0, view.w - 1) * 1280 / view.w;
        raw.touch_y = std::clamp(point.y - view.y, 0, view.h - 1) * 720 / view.h;
    }

    void apply_touch(const RawInput& raw, std::uint64_t ms) {
        touch_pan_ = {};
        if (!raw.touch) {
            if (touching_ && touch_.End() && touch_context_ == context())
                input::DispatchBattleTap(router_, touch_x_, touch_y_, ms);
            touching_ = false;
            touch_blocked_ = false;
            router_.Feed(input::Source::Touch, {}, ms);
            return;
        }
        if (touch_blocked_) return;
        if (!touching_) {
            if (router_.PointerButtonsHeld()) {
                touch_blocked_ = true;
                return;
            }
            touching_ = true;
            touch_context_ = context();
            touch_.Begin(raw.touch_x, raw.touch_y);
        }
        if (touch_context_ != context()) {
            touch_.Cancel();
            touching_ = false;
            touch_blocked_ = true;
            router_.Feed(input::Source::Touch, {}, ms);
            return;
        }
        touch_x_ = raw.touch_x * g_ScreenX / 1280;
        touch_y_ = raw.touch_y * g_ScreenY / 720;
        touch_pan_ = touch_.Move(raw.touch_x, raw.touch_y);
        const auto scroll = input::PanToCamera(touch_pan_.dx, touch_pan_.dy);
        input::Sample sample;
        if (touch_context_ == input::BattlePadContext::Battle) {
            const auto set = [&](bool held, EKeyAction action) {
                if (const auto key = g_Config.m_KeyActions[action]; held && key) sample.keys.set(key);
            };
            set(scroll.left, KA_SCROLL_LEFT); set(scroll.right, KA_SCROLL_RIGHT);
            set(scroll.up, KA_SCROLL_UP); set(scroll.down, KA_SCROLL_DOWN);
        }
        router_.Feed(input::Source::Touch, sample, ms);
    }

    void update_camera() {
        if (context() != input::BattlePadContext::Battle || g_MatrixMap->IsPaused()) {
            input::camera_motion::Reset();
            return;
        }
        auto unscaled = camera_buttons_;
        unscaled[0] |= router_.X() < 4;
        unscaled[1] |= router_.X() > g_ScreenX - 4;
        unscaled[2] |= router_.Y() < 4;
        unscaled[3] |= router_.Y() > g_ScreenY - 4;
        input::camera_motion::Set({camera_stick_.x, camera_stick_.y, touch_pan_.dx, touch_pan_.dy, unscaled});
    }

    HWND window_;
    WindowsBattleHooks hooks_;
    std::filesystem::path mailbox_, diagnostics_;
    std::optional<mailbox::Sample> pending_ack_;
    RawInput scripted_raw_;
    std::uint64_t last_sequence_{};
    std::unique_ptr<ControllerSubsystem> controller_;
    input::EngineSink sink_;
    input::Router router_{sink_};
    matrix::platform3g::AppletEngineEvents events_;
    input::BattlePadContextGate pad_;
    input::TouchGesture touch_;
    input::TouchGesture::Motion touch_pan_;
    input::StickPoint camera_stick_;
    std::array<bool, 4> camera_buttons_{};
    input::ZoomRepeat zoom_;
    input::BattlePadContext touch_context_{};
    std::bitset<256> saved_keys_;
    loop::Clock::time_point start_{}, last_poll_{}, next_stop_check_{}, next_frame_{}, inactive_since_{};
    loop::Clock::time_point next_checkpoint_{}, last_draw_{};
    loop::Clock::duration inactive_total_{};
    std::uint64_t rendered_{};
    unsigned buttons_{};
    float pointer_x_{}, pointer_y_{};
    int touch_x_{}, touch_y_{}, weapon_heat_{}, frame_ms_{};
    bool touching_{}, wait_mouse_release_{true}, touch_blocked_{}, weapon_fired_{};
    std::optional<bool> last_paused_;
    bool capture_requested_{std::getenv("SRHD_HOSTVIEW_BATTLE_FRAMES") != nullptr}, capture_held_{}, ready_{};
};
}

std::unique_ptr<loop::Backend> MakeWindowsBattleLoop(void* window, WindowsBattleHooks hooks) {
    return std::make_unique<BattleBackend>(static_cast<HWND>(window), hooks);
}
}
