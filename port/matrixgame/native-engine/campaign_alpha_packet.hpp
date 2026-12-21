// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "campaign_alpha_request.hpp"
#include <cstdint>
#include <vector>
namespace srhd_awa::matrixgame::campaign_alpha {
struct Packet {
    std::vector<std::uint32_t> input,output;
    unsigned pairs{},height{};
    bool Build(const platform::renderer_platform::CampaignAlphaRequest& request);
    void Publish(const platform::renderer_platform::CampaignAlphaRequest& request) const;
};
}
