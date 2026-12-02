// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <optional>
#include "native_frame_report_window.hpp"
#include "native_loop.hpp"
#include "platform_switch.hpp"
namespace srhd_awa::matrixgame::native_loop {
class SwitchBackend final:public Backend {
public:
    SwitchBackend(platform3g::SwitchWindow& window,platform3g::DekoDevice& device,std::optional<std::uint64_t> battle_mask={})
        :window_(window),device_(device),battle_mask_(battle_mask){}
    void Pump()override;void Idle()override;void Draw(CForm&)override;
    void BeginRun() noexcept override;
    void EndRun(bool interrupted) noexcept override;
private:
    void ReportFrameCounters(FrameReportWindow::Sample sample);
    platform3g::SwitchWindow& window_;platform3g::DekoDevice& device_;
    std::optional<std::uint64_t> battle_mask_;
    bool reported_mask_{};
    std::optional<profile_clock::Timestamp> last_input_pump_;
    FrameReportWindow report_window_;
    platform3g::DekoDevice::DiagnosticCounters report_base_{};
};
}
