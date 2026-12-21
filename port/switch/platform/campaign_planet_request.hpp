// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstdint>

namespace srhd_awa::platform::renderer_platform {
struct CampaignPlanetLayer {
    const void* pixels{};
    int width{}, height{}, pitch{}, bytes_per_pixel{}, map_offset{};
    const void* palette{};
    unsigned variant{};
};
struct CampaignPlanetRequest {
    void* pixels{};
    int width{}, height{}, pitch{};
    int left{}, top{}, right{}, bottom{}, center_x{}, center_y{};
    const void* geometry{};
    const void* light{};
    std::uint32_t width_mask{};
    std::array<CampaignPlanetLayer,4> layers{};
    unsigned layer_count{};
    using ReferenceDraw = void(*)(const CampaignPlanetRequest&,void*,int,int,int,int,int);
    ReferenceDraw reference_draw{};
};
}
