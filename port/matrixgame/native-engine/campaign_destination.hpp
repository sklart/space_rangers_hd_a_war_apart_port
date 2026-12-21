// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace srhd_awa::matrixgame::campaign_destination {
inline void Read(std::span<std::uint32_t> words, const void* pixels, int pitch,
                 int x, int y, int width, int height) {
    const auto* source=static_cast<const std::byte*>(pixels)+std::size_t(y)*pitch+std::size_t(x)*2;
    const auto pairs=(std::size_t(width)+1)/2;
    for(int row=0;row<height;++row) {
        auto* destination=words.data()+std::size_t(row)*pairs;
        // The shader preserves the unused half of the last word on odd rows.
        if(width&1)destination[pairs-1]=0;
        std::memcpy(destination,source+std::size_t(row)*pitch,std::size_t(width)*2);
    }
}
inline void Publish(std::span<const std::uint32_t> words, void* pixels, int pitch,
                    int x, int y, int width, int height) {
    auto* destination=static_cast<std::byte*>(pixels)+std::size_t(y)*pitch+std::size_t(x)*2;
    const auto pairs=(std::size_t(width)+1)/2;
    for(int row=0;row<height;++row)
        std::memcpy(destination+std::size_t(row)*pitch,words.data()+std::size_t(row)*pairs,std::size_t(width)*2);
}
}
