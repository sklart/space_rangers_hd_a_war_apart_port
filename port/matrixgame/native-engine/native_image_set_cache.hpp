// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
namespace srhd_awa::matrixgame::platform3g {
// CPU-side weak keys and an arena-borrowed GPU address; no resource ownership.
template<class Image,std::size_t Slots>class NativeImageSetCache {
    struct Key {std::weak_ptr<Image> owner;const Image* identity{};};
    struct Entry {std::array<Key,Slots> keys;std::uint64_t address{};unsigned slots{};};
    static constexpr unsigned History=4;
    static constexpr unsigned ExtendedSlots=64;
    std::array<Entry,History> entries_{};
    std::array<Entry,ExtendedSlots> extended_{};
    std::uint64_t extended_valid_{};
    std::optional<std::uint64_t> empty_address_;
    unsigned empty_slots_{};
    unsigned next_{},size_{};
public:
    using Images=std::array<std::shared_ptr<Image>,Slots>;
    std::optional<std::uint64_t> FindEmpty(unsigned slots=Slots)const noexcept{
        return slots<=empty_slots_?empty_address_:std::nullopt;
    }
    void PublishEmpty(std::uint64_t address,unsigned slots=Slots)noexcept{empty_address_=address;empty_slots_=slots;}
    bool Find(const Images& images,std::uint64_t& address,bool history=false,bool extended=false,unsigned slots=Slots)const noexcept{
        const auto count=history?size_:unsigned(size_!=0);
        for(unsigned offset=0;offset<count;++offset){
            const auto& entry=entries_[(next_+History-1-offset)%History];
            if(entry.slots>=slots && Matches(entry,images)){address=entry.address;return true;}
        }
        if(extended && extended_valid_){
            const auto slot=ExtendedSlot(images);
            if((extended_valid_&(std::uint64_t{1}<<slot)) && extended_[slot].slots>=slots && Matches(extended_[slot],images)){
                address=extended_[slot].address;
                return true;
            }
        }
        return false;
    }
    void Publish(const Images& images,std::uint64_t address,bool history=false,bool extended=false,unsigned slots=Slots)noexcept{
        const auto slot=history?next_:0;
        auto& entry=entries_[slot];
        for(std::size_t i=0;i<Slots;++i){entry.keys[i].owner=images[i];entry.keys[i].identity=images[i].get();}
        entry.address=address;
        entry.slots=slots;
        if(extended){
            const auto index=ExtendedSlot(images);
            extended_[index]=entry;
            extended_valid_|=std::uint64_t{1}<<index;
        }
        next_=(slot+1)%History;
        if(!history)size_=1;
        else if(size_<History)++size_;
    }
    void Invalidate()noexcept{
        entries_={};next_=size_=0;
        empty_address_.reset();
        empty_slots_=0;
        while(extended_valid_){
            extended_[std::countr_zero(extended_valid_)]={};
            extended_valid_&=extended_valid_-1;
        }
    }
private:
    static unsigned ExtendedSlot(const Images& images)noexcept{
        std::uint64_t hash{};
        for(const auto& image:images){
            const auto identity=std::uint64_t(reinterpret_cast<std::uintptr_t>(image.get()));
            hash=std::rotl(hash,9)^identity;
        }
        hash^=hash>>31;
        hash*=0x9e3779b97f4a7c15ull;
        return unsigned(hash>>58);
    }
    static bool Matches(const Entry& entry,const Images& images)noexcept{
        for(std::size_t i=0;i<Slots;++i){
            const auto& key=entry.keys[i];
            if(key.identity!=images[i].get())return false;
            if(images[i] && (key.owner.owner_before(images[i]) || images[i].owner_before(key.owner)))return false;
        }
        return true;
    }
};
}
