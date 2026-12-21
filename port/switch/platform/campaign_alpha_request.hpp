// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
namespace srhd_awa::platform::renderer_platform {
enum class CampaignAlphaMode : unsigned { Bgra, Indexed, Atmosphere };
struct CampaignAlphaRequest {
    void* destination{};
    int dest_width{}, dest_height{}, dest_pitch{}, dest_x{}, dest_y{};
    const void* source{};
    int source_width{}, source_height{}, source_pitch{}, source_x{}, source_y{};
    int width{}, height{};
    const void* palette{};
    CampaignAlphaMode mode{};
    using ReferenceDraw=void(*)(const CampaignAlphaRequest&,void*,int);
    ReferenceDraw reference_draw{};
};
// Transfer/readback overhead dominates small sprites. These are conservative
// experiment thresholds, independent of the package version or screen size.
inline bool LargeCampaignAlpha(const CampaignAlphaRequest& r) noexcept {
    if(r.width<=0 || r.height<=0)return false;
    const auto minimum=r.mode==CampaignAlphaMode::Bgra?65536u:r.mode==CampaignAlphaMode::Indexed?32768u:16384u;
    return std::uint64_t(r.width)*r.height>=minimum;
}
}
