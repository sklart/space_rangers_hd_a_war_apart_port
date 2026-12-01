// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>
#include <optional>
#include "native_vertex_scratch.hpp"
namespace srhd_awa::matrixgame::platform3g {
// All indices must have been range-checked before MarkFirst. Scratch storage
// is local to the draw and never retains buffer or GPU owners.
class NativeVertexMarks {
    static constexpr std::size_t InlineWords=8;
    std::array<std::uint64_t,InlineWords> inline_{};
    std::vector<std::uint64_t> large_;
    std::optional<NativeVertexScratch<std::uint64_t>::Lease> lease_;
    std::span<std::uint64_t> words_;
public:
    explicit NativeVertexMarks(std::size_t count){
        const auto words=count/64+(count%64!=0);
        if(words>InlineWords){large_.resize(words);words_=large_;}
        else words_=std::span{inline_}.first(words);
    }
    NativeVertexMarks(std::size_t count,NativeVertexScratch<std::uint64_t>& scratch){
        const auto words=count/64+(count%64!=0);
        if(words>InlineWords){lease_.emplace(scratch,words);words_=lease_->Values();}
        else words_=std::span{inline_}.first(words);
    }
    NativeVertexMarks(const NativeVertexMarks&)=delete;
    NativeVertexMarks& operator=(const NativeVertexMarks&)=delete;
    NativeVertexMarks(NativeVertexMarks&&)=delete;
    NativeVertexMarks& operator=(NativeVertexMarks&&)=delete;
    bool MarkFirst(std::size_t index)noexcept{
        auto& word=words_[index/64];const auto mask=std::uint64_t(1)<<(index%64);
        if(word&mask)return false;word|=mask;return true;
    }
    bool Covers(std::size_t count)const noexcept{
        for(std::size_t i=0;i<count/64;++i)if(words_[i]!=~std::uint64_t{0})return false;
        const auto tail=count%64;
        return !tail || words_[count/64]==(std::uint64_t{1}<<tail)-1;
    }
    template<class Visit>
    std::size_t VisitUnmarkedPrefix(std::size_t count,Visit&& visit)const{
        std::size_t holes=0;
        for(std::size_t begin=0;begin<count;begin+=64){
            auto unmarked=~words_[begin/64];
            const auto left=count-begin;
            if(left<64)unmarked&=(std::uint64_t{1}<<left)-1;
            while(unmarked){
                const unsigned first=std::countr_zero(unmarked);
                const unsigned length=std::countr_one(unmarked>>first);
                visit(begin+first,length);
                holes+=length;
                if(first+length==64)break;
                unmarked&=~std::uint64_t{0}<<(first+length);
            }
        }
        return holes;
    }
};
}
