// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
namespace srhd_awa::matrixgame::platform3g {
// CPU-side weak keys and an arena-borrowed GPU address; no resource ownership.
template<class Image,std::size_t Slots>class NativeImageSetCache {
    struct Key {std::weak_ptr<Image> owner;const Image* identity{};};
    std::array<Key,Slots> keys_{};std::uint64_t address_{};bool valid_{};
public:
    using Images=std::array<std::shared_ptr<Image>,Slots>;
    bool Find(const Images& images,std::uint64_t& address)const noexcept{
        if(!valid_)return false;
        for(std::size_t i=0;i<Slots;++i){
            if(keys_[i].identity!=images[i].get())return false;
            if(images[i] && (keys_[i].owner.owner_before(images[i]) || images[i].owner_before(keys_[i].owner)))return false;
        }
        address=address_;return true;
    }
    void Publish(const Images& images,std::uint64_t address)noexcept{
        for(std::size_t i=0;i<Slots;++i){keys_[i].owner=images[i];keys_[i].identity=images[i].get();}
        address_=address;valid_=true;
    }
    void Invalidate()noexcept{for(auto& key:keys_){key.owner.reset();key.identity=nullptr;}address_=0;valid_=false;}
};
}
