// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <type_traits>

namespace srhd_awa::matrixgame::platform3g {
// All addresses refer to the current list's retained upload storage.
template<class Key> class NativeUniformCache {
    static_assert(std::is_trivially_copyable_v<Key>);
    struct Entry {std::array<std::byte,sizeof(Key)> bytes;std::uint64_t address;};
    static constexpr unsigned Slots=4;
    std::array<Entry,Slots> entries_{};
    unsigned next_{},size_{};
    std::uint64_t generation_{};
public:
    template<class Match>
    std::optional<std::uint64_t> FindMatching(bool history,Match match)const noexcept{
        const auto count=history?size_:unsigned(size_!=0);
        for(unsigned i=0;i<count;++i){
            const auto& entry=entries_[(next_+Slots-1-i)%Slots];
            if(match(entry.bytes.data()))return entry.address;
        }
        return {};
    }
    std::optional<std::uint64_t> Find(const Key& key,bool history)const noexcept{
        return FindMatching(history,[&](const std::byte* bytes){return std::memcmp(bytes,&key,sizeof(key))==0;});
    }
    void Publish(const Key& key,std::uint64_t address,bool history)noexcept{
        const auto slot=history?next_:0;
        auto& entry=entries_[slot];
        std::memcpy(entry.bytes.data(),&key,sizeof(key));
        entry.address=address;
        next_=(slot+1)%Slots;
        if(!history)size_=1;
        else if(size_<Slots)++size_;
    }
    std::uint64_t Generation()const noexcept{return generation_;}
    void Invalidate()noexcept{next_=size_=0;++generation_;}
};
}
