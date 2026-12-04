// SPDX-License-Identifier: GPL-2.0-or-later
#include "windows_campaign.hpp"
#include "native_rangers_interface.hpp"
#include "output_paths_backend.hpp"
#include "planet_battle_presentation.hpp"
#include "windows_battle_video.hpp"
#include "rangers_host_callbacks.hpp"
#include "rangers_robot_input_settings.hpp"
#include "renderer_platform.hpp"
#include "stage_log.hpp"
#include "units/aPlayer.hpp"
#include "units/GR_Main.hpp"
#include "units/Rangers.hpp"
#include "units/Robot.hpp"
#include "win32_compat_messages.hpp"
#include "windows_battle_loop.hpp"
#include "host_frame_capture.hpp"
#include "runtime_platform.hpp"
#include "transition_backend.hpp"
#include <cstdio>
#include <memory>
#include <optional>
#include <span>
#include <utility>

namespace srhd_awa::hostview {
namespace {
namespace battle = platform::planet_battle;
namespace campaign_video = platform::renderer_platform;
namespace input = platform::win32_compat;
namespace log = platform::stage_log;

class WindowsCampaign;
thread_local WindowsCampaign* campaign{};
void CaptureBattleFrame();
unsigned CapturedBattleFrames();

class WindowsCampaign final : public battle::Provider {
public:
    WindowsCampaign(const std::filesystem::path& resources, const std::filesystem::path& user)
        : resources_(resources.wstring()), output_((user / "matrixgame").wstring()),
          stage_(user.parent_path()) {}

    void Install() {
        presentation_.reset();
        interface_.reset();
        video_.reset();
        try {
            auto display = WindowsBattleVideo::Create(campaign_video::NativeWindow());
            if (!display) {
                log::Log("HOSTVIEW MatrixGame unavailable without a Windows SDL window");
                return;
            }
            matrixgame::OriginalGameOptions options{};
            options.module = display->Module();
            options.window = display->Window().Identity();
            options.window_provider = &display->Window();
            options.device_provider = &display->Device();
            options.resource_root = resources_.c_str();
            auto robot_interface = std::make_unique<matrixgame::NativeRangersInterface>(
                options, matrixgame::RangersLegacyReferenceTag{});
            robot_interface->Install(matrixgame::MakeRangersHostCallbacks());
            presentation_.emplace(*this);
            video_ = std::move(display);
            interface_ = std::move(robot_interface);
            log::Log("HOSTVIEW MatrixGame D3D9 interface installed");
        } catch (const std::exception& error) {
            log::Log((std::string("HOSTVIEW MatrixGame setup failed: ") + error.what()).c_str());
        }
    }

    std::unique_ptr<battle::Lease> Capture() override {
        return std::make_unique<BattleLease>(*this);
    }

    void CaptureFrame() {
        const auto file = stage_ / ("map-frame-" + std::to_string(captured_ + 1) + ".png");
        if (video_->CaptureFrame(file)) ++captured_;
    }

    unsigned CapturedFrames() const { return captured_; }

    void ObserveGovernmentStart() noexcept {
        battle_origin_.reset();
        if (const auto* player = aPlayer::GetPlayer()) {
            battle_origin_ = BattleOrigin{battle_number_ + 1, static_cast<std::uint32_t>(player->Id),
                player->PlanetBattleHistory.length(), player->Money, player->TotalExperience};
        }
    }

    void ObserveGovernmentResult(int completion) noexcept {
        const auto before = std::exchange(battle_origin_, std::nullopt);
        if (!before || before->number != battle_number_) return;
        const auto* player = aPlayer::GetPlayer();
        if (!player || player->Id != before->ship) return;
        const auto count = player->PlanetBattleHistory.length();
        if (count != before->history_count + 1) return;
        const auto& entry = player->PlanetBattleHistory[count - 1];
        const auto& stats = entry.Statistics;
        const auto& returned = Robot::RobotBattleStatistics;
        const bool same_statistics = stats.SignedTimeMs == returned.SignedTimeMs &&
            stats.RobotsBuilt == returned.RobotsBuilt && stats.RobotsDestroyed == returned.RobotsDestroyed &&
            stats.TurretsBuilt == returned.TurretsBuilt && stats.TurretsDestroyed == returned.TurretsDestroyed &&
            stats.BuildingsDestroyed == returned.BuildingsDestroyed;
        std::printf("HOSTVIEW_GOV_BATTLE_RESULT {\"battle\":%u,\"ship\":%u,\"map_id\":%d,"
                    "\"completion\":%d,\"history_completion\":%d,\"history_before\":%lld,"
                    "\"history_after\":%lld,\"date_turn\":%d,\"money_before\":%d,\"money_after\":%d,"
                    "\"experience_before\":%d,\"experience_after\":%d,\"statistics_match\":%s,"
                    "\"signed_time_ms\":%d,\"robots_built\":%d,\"robots_destroyed\":%d,"
                    "\"turrets_built\":%d,\"turrets_destroyed\":%d,\"buildings_destroyed\":%d}\n",
                    battle_number_, static_cast<unsigned>(player->Id), entry.MapId, completion,
                    entry.CompletionMode, static_cast<long long>(before->history_count),
                    static_cast<long long>(count), entry.DateTurn, before->money, player->Money,
                    before->experience, player->TotalExperience, same_statistics ? "true" : "false",
                    stats.SignedTimeMs, stats.RobotsBuilt, stats.RobotsDestroyed, stats.TurretsBuilt,
                    stats.TurretsDestroyed, stats.BuildingsDestroyed);
        std::fflush(stdout);
    }

private:
    struct BattleOrigin {
        unsigned number;
        std::uint32_t ship;
        std::int64_t history_count;
        std::int32_t money, experience;
    };

    class BattleLease final : public battle::Lease {
    public:
        explicit BattleLease(WindowsCampaign& owner) : owner_(owner) {}
        ~BattleLease() override { Restore(); }

        void EnterBattle() override {
            if (suspended_ || !owner_.video_) throw std::logic_error("MatrixGame display is unavailable");
            auto& display = *owner_.video_;
            output_ = std::make_unique<matrixgame::output_paths::NativeScope>(owner_.output_.c_str());
            input::CancelCampaignInputForBattle();
            platform::rangers_robot_input_settings::Load(GR_Main::UserSettingsConfig);
            if (platform::runtime_platform::BackgroundWindow()) {
                const auto& frame = platform::host_frame_capture::last_frame;
                const auto bytes = std::as_bytes(std::span(frame.pixels));
                loading_.emplace(matrixgame::native_form::ScreenshotPixels{
                    static_cast<unsigned>(frame.width), static_cast<unsigned>(frame.height),
                    static_cast<unsigned>(frame.width * sizeof(std::uint16_t)),
                    matrixgame::native_form::ScreenshotFormat::Rgb565,
                    std::vector<std::byte>(bytes.begin(), bytes.end())});
            }
            backend_ = MakeWindowsBattleLoop(display.Window().Identity(), {
                .capture_frame = &CaptureBattleFrame,
                .frame_count = &CapturedBattleFrames,
                .read_scenario = &input::ReadHostScenarioInput,
                .acknowledge_scenario = &input::AcknowledgeHostScenarioInput,
                .campaign_window = true,
            });
            loop_ = std::make_unique<matrixgame::native_loop::Scope>(*backend_);
            campaign_video::SuspendSdlPresentationForBattle();
            suspended_ = true;
            const auto handles = display.Device().ReadLegacyHandles();
            Robot::RobotSettings.Direct3D = reinterpret_cast<void*>(handles.api);
            Robot::RobotSettings.Device = reinterpret_cast<void*>(handles.device);
            display.Show(true);
            ++owner_.battle_number_;
            log::Log("HOSTVIEW MatrixGame took presentation");
        }

        void Restore() noexcept override {
            loop_.reset();
            backend_.reset();
            loading_.reset();
            output_.reset();
            if (!suspended_) return;
            Robot::RobotSettings.Direct3D = nullptr;
            Robot::RobotSettings.Device = nullptr;
            owner_.video_->Show(false);
            campaign_video::ResumeSdlPresentationAfterBattle();
            input::CancelCampaignInputForBattle();
            suspended_ = false;
            log::Log("HOSTVIEW campaign regained presentation");
        }

        bool UsesNativeWindow() const noexcept override { return !!owner_.video_; }

    private:
        WindowsCampaign& owner_;
        std::optional<matrixgame::transition::LoadingCaptureScope> loading_;
        std::unique_ptr<matrixgame::output_paths::NativeScope> output_;
        std::unique_ptr<matrixgame::native_loop::Backend> backend_;
        std::unique_ptr<matrixgame::native_loop::Scope> loop_;
        bool suspended_{};
    };

    std::wstring resources_, output_;
    std::filesystem::path stage_;
    unsigned captured_{}, battle_number_{};
    std::optional<BattleOrigin> battle_origin_;
    std::unique_ptr<WindowsBattleVideo> video_;
    std::unique_ptr<matrixgame::NativeRangersInterface> interface_;
    std::optional<battle::Scope> presentation_;
};

void CaptureBattleFrame() { campaign->CaptureFrame(); }
unsigned CapturedBattleFrames() { return campaign->CapturedFrames(); }
}

bool InstallWindowsMatrixGame() {
    if (!campaign) return false;
    campaign->Install();
    return true;
}

void ObserveWindowsGovernmentBattleStart() noexcept {
    if (campaign) campaign->ObserveGovernmentStart();
}

void ObserveWindowsGovernmentBattle(int completion) noexcept {
    if (campaign && completion >= 2 && completion <= 4) campaign->ObserveGovernmentResult(completion);
}

void RunWindowsCampaign(const std::filesystem::path& resources, const std::filesystem::path& user) {
    WindowsCampaign runtime(resources, user);
    struct Active {
        explicit Active(WindowsCampaign& value) { campaign = &value; }
        ~Active() { campaign = nullptr; }
    } active(runtime);
    Rangers::ProgramMain();
}
}
