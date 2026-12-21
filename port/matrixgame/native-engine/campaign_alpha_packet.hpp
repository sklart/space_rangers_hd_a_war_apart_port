// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "campaign_alpha_request.hpp"
#include "campaign_frame_layout.hpp"
#include <cstdint>
#include <span>
namespace srhd_awa::matrixgame::campaign_alpha {
struct Packet {
    unsigned pairs{},height{};
    std::size_t input_words{},row_words{};
    bool Plan(const platform::renderer_platform::CampaignAlphaRequest& request);
    void Pack(const platform::renderer_platform::CampaignAlphaRequest& request,std::span<std::uint32_t> input) const;
    static void FrameOutput(std::span<std::uint32_t> input,const CampaignFrameLayout& layout){layout.Encode(input.subspan(8,4));}
    std::size_t OutputWords() const { return std::size_t(pairs)*height; }
    void ReadDestination(const platform::renderer_platform::CampaignAlphaRequest& request,std::span<std::uint32_t> output) const;
    void Publish(const platform::renderer_platform::CampaignAlphaRequest& request,std::span<const std::uint32_t> output) const;
};
}
