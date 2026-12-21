// SPDX-License-Identifier: GPL-2.0-or-later
#include "original_game.hpp"

#include "diagnostics.hpp"
#include "native_loop_switch.hpp"
#include "native_rangers_interface.hpp"
#include "rangers_host_callbacks.hpp"
#include "switch_services.hpp"
#include "win32_compat_messages.hpp"
#include "units/GR_Main.hpp"
#include "units/Rangers.hpp"
#include "units/Robot.hpp"

#include <cstdio>
#include <fstream>
#include <stdexcept>

namespace {
namespace diagnostics = srhd_awa::platform::diagnostics;
namespace matrixgame = srhd_awa::matrixgame;
matrixgame::NativeRangersInterface* active_robot{};

struct RobotBridge {
    explicit RobotBridge(matrixgame::NativeRangersInterface& robot) {
        if (active_robot) throw std::logic_error("Robot bridge already active");
        active_robot = &robot;
    }
    ~RobotBridge() { active_robot = nullptr; }
    RobotBridge(const RobotBridge&) = delete;
    RobotBridge& operator=(const RobotBridge&) = delete;
};

struct CampaignAppletInput {
    CampaignAppletInput() { appletHook(&cookie, OnApplet, nullptr); }
    ~CampaignAppletInput() { appletUnhook(&cookie); }
    CampaignAppletInput(const CampaignAppletInput&) = delete;
    CampaignAppletInput& operator=(const CampaignAppletInput&) = delete;
private:
    static void OnApplet(AppletHookType type, void*) noexcept {
        if (type == AppletHookType_OnResume ||
            (type == AppletHookType_OnFocusState && appletGetFocusState() == AppletFocusState_InFocus))
            srhd_awa::platform::win32_compat::NotifyInputResumed();
    }
    AppletHookCookie cookie{};
};
}

extern "C" void __real__ZN5Robot22InitializeRobotRuntimeEv();
extern "C" void __wrap__ZN5Robot22InitializeRobotRuntimeEv() {
    __real__ZN5Robot22InitializeRobotRuntimeEv();
    if (!active_robot) throw std::logic_error("native Robot bridge absent");
    if (!GR_Main::IsInstallFeatureEnabled(pas::WideString(u"Robot"))) return;
    if (Robot::RobotInterface || Robot::RobotModule)
        throw std::logic_error("Robot runtime already owns a module");
    active_robot->Install(matrixgame::MakeRangersHostCallbacks());
    diagnostics::Event(diagnostics::Category::MatrixGame, diagnostics::Level::Info, "robot_interface_installed");
}

namespace srhd_awa::app {

void RunOriginalGame(const StoragePaths& paths,
                     std::optional<matrixgame::platform3g::OptimizationBits> battle_options) {
    SwitchPresentation presentation;
    auto& window = presentation.window;
    auto& device = presentation.device;
    matrixgame::NativeGameOptions options{window, device};
    options.draw_sink = &device;
    const auto game = paths.game.generic_wstring();
    const auto battle_output = paths.BattleOutputRoot().generic_wstring();
    options.resource_root = game.c_str();
    options.output_root = battle_output.c_str();
    options.output_layout = matrixgame::output_paths::Layout::Product;
    std::ifstream arcade_renderer(paths.user / "config" / "arcade-polygon-renderer.txt");
    std::string arcade_mode;
    arcade_renderer >> arcade_mode;
    options.arcade_gpu_polygons = arcade_mode == "gpu";
    std::fprintf(stderr, "[ARCADE_RENDERER] polygons=%s\n", options.arcade_gpu_polygons ? "gpu" : "cpu");
    std::ifstream campaign_renderer(paths.user / "config" / "campaign-planet-renderer.txt");
    std::string campaign_mode;
    campaign_renderer >> campaign_mode;
    options.campaign_gpu_planets = campaign_mode == "gpu";
    std::fprintf(stderr, "[CAMPAIGN_RENDERER] planets=%s\n", options.campaign_gpu_planets ? "gpu" : "cpu");
    std::ifstream alpha_renderer(paths.user / "config" / "campaign-alpha-renderer.txt");
    std::string alpha_mode;
    alpha_renderer >> alpha_mode;
    options.campaign_gpu_alpha = alpha_mode == "gpu";
    std::fprintf(stderr, "[CAMPAIGN_RENDERER] alpha=%s\n", options.campaign_gpu_alpha ? "gpu" : "cpu");
    std::ifstream sprite_renderer(paths.user / "config" / "campaign-sprite-renderer.txt");
    std::string sprite_mode;
    sprite_renderer >> sprite_mode;
    options.campaign_gpu_sprites = sprite_mode == "gpu";
    std::fprintf(stderr, "[CAMPAIGN_RENDERER] sprites=%s\n", options.campaign_gpu_sprites ? "gpu" : "cpu");
    std::ifstream frame_renderer(paths.user / "config" / "campaign-frame-renderer.txt");
    std::string frame_mode;
    frame_renderer >> frame_mode;
    options.campaign_gpu_frame = frame_mode == "gpu";
    std::fprintf(stderr, "[CAMPAIGN_RENDERER] frame=%s\n", options.campaign_gpu_frame ? "gpu" : "cpu");
    std::ifstream ui_renderer(paths.user / "config" / "campaign-ui-renderer.txt");
    std::string ui_mode;
    ui_renderer >> ui_mode;
    options.campaign_gpu_ui = ui_mode == "gpu";
    std::fprintf(stderr, "[CAMPAIGN_RENDERER] ui=%s\n", options.campaign_gpu_ui ? "gpu" : "cpu");
    matrixgame::NativeRangersInterface robot(options);
    matrixgame::native_loop::SwitchBackend backend(window, device, battle_options);
    matrixgame::native_loop::Scope battle_loop(backend);
    RobotBridge bridge(robot);
    CampaignAppletInput applet_input;
    diagnostics::Event(diagnostics::Category::Rangers, diagnostics::Level::Info, "campaign_started");
    Rangers::ProgramMain();
    diagnostics::Event(diagnostics::Category::Rangers, diagnostics::Level::Info, "campaign_finished");
}

}  // namespace srhd_awa::app
