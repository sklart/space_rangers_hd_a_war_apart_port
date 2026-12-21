// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "campaign_sprite_batch.hpp"
#include "campaign_frame_layout.hpp"
#include <span>
#include <vector>

namespace srhd_awa::matrixgame::campaign_sprite {
struct Packet {
    int left{},top{},width{},height{},pairs{};
    std::size_t input_words{},covered_pixels{};
    bool Plan(const platform::renderer_platform::CampaignSpriteBatchRequest& request);
    bool Pack(const platform::renderer_platform::CampaignSpriteBatchRequest& request,std::span<std::uint32_t> input) const;
    static void FrameOutput(std::span<std::uint32_t> input,const CampaignFrameLayout& layout){layout.Encode(input.subspan(4,4));}
    std::size_t OutputWords() const {return std::size_t(pairs)*height;}
    void ReadDestination(const platform::renderer_platform::CampaignSpriteBatchRequest& request,std::span<std::uint32_t> output) const;
    void Publish(const platform::renderer_platform::CampaignSpriteBatchRequest& request,std::span<const std::uint32_t> output) const;
private:
    struct Plane {std::size_t source,offset;int left,top,right,bottom,width,height;};
    std::vector<Plane> planes_;
    std::vector<std::uint32_t> tile_offsets_,tile_indices_,tile_cursors_;
    unsigned tile_columns_{};
    std::size_t pixels_offset_{};
};
}
