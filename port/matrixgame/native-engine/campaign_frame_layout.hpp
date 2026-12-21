// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>

namespace srhd_awa::matrixgame {
enum class CampaignComputeProgram { Planet, Alpha, Sprite };

// GPU dispatches own complete packed RGB565 words. An odd left coordinate
// requires one additional leading half-word; the shader preserves that pixel.
struct CampaignFrameLayout {
    int pitch{},left{},top{},width{},height{};
    unsigned Pairs() const {return unsigned(width+(left&1)+1)/2;}
    std::size_t FirstByte() const {return std::size_t(top)*pitch+std::size_t(left&~1)*2;}
    std::size_t LastByte() const {return FirstByte()+std::size_t(height-1)*pitch+std::size_t(Pairs())*4;}
    void Encode(std::span<std::uint32_t> input) const {
        input[0]=unsigned(pitch)/4;input[1]=left;input[2]=top;input[3]=Pairs();
    }
};
}
