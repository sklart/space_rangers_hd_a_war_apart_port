// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "campaign_planet_request.hpp"
#include <cstdint>
#include <vector>
namespace srhd_awa::matrixgame::campaign_planet {
struct Packet {
    std::vector<std::uint32_t> input, output;
    int left{}, top{}, width{}, height{}, pairs{};
    bool Build(const platform::renderer_platform::CampaignPlanetRequest& request);
    void Publish(const platform::renderer_platform::CampaignPlanetRequest& request) const;
};
}
