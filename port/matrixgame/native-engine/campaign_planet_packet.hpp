// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "campaign_planet_request.hpp"
#include "campaign_frame_layout.hpp"
#include <cstdint>
#include <span>
#include <vector>
namespace srhd_awa::matrixgame::campaign_planet {
struct Packet {
    int left{}, top{}, width{}, height{}, pairs{};
    std::size_t input_words{};
    bool Plan(const platform::renderer_platform::CampaignPlanetRequest& request);
    bool Pack(const platform::renderer_platform::CampaignPlanetRequest& request,std::span<std::uint32_t> input) const;
    static void FrameOutput(std::span<std::uint32_t> input,const CampaignFrameLayout& layout){layout.Encode(input.subspan(32,4));}
    std::size_t OutputWords() const { return std::size_t(pairs)*height; }
    void ReadDestination(const platform::renderer_platform::CampaignPlanetRequest& request,std::span<std::uint32_t> output) const;
    void Publish(const platform::renderer_platform::CampaignPlanetRequest& request,std::span<const std::uint32_t> output) const;
private:
    struct Row {int first{},count{},dest_x{},geometry_y{},light_y{};std::size_t offset{};};
    std::vector<Row> rows_;
    int min_source_{},max_source_{};
    std::size_t light_table_offset_{};
};
}
