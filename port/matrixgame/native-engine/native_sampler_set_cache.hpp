// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <bit>
#include <cstdint>
#include "native_uniform_cache.hpp"
namespace srhd_awa::matrixgame::platform3g {
// Addresses are borrowed from the current upload arena and must be forgotten
// before that arena is retired or reused.
class NativeSamplerSetCache {
public:
 using Key=std::array<std::array<std::uint32_t,8>,8>;
 template<class Samplers>
 static Key MakeSampledKey(const Samplers& samplers,unsigned sampled_slots)noexcept{
  Key key{};
  for(auto remaining=sampled_slots;remaining;remaining&=remaining-1){
   const auto i=std::countr_zero(remaining);
   key[i]=samplers[i].Words();
  }
  return key;
 }
private:
 NativeUniformCache<Key> addresses_;
public:
 bool Find(const Key& key,std::uint64_t& address,bool history=false)const noexcept{
  const auto hit=addresses_.Find(key,history);
  if(!hit)return false;
  address=*hit;return true;
 }
 bool FindSampled(const Key& key,unsigned sampled_slots,std::uint64_t& address,bool history=false)const noexcept{
  // Entries describe every uploaded descriptor. Only the slots sampled by
  // the current shader must match; future draws can compare different slots.
  const auto hit=addresses_.FindMatching(history,[&](const std::byte* bytes){
   for(auto remaining=sampled_slots;remaining;remaining&=remaining-1){
    const auto i=std::countr_zero(remaining);
    if(std::memcmp(bytes+i*sizeof(Key::value_type),key[i].data(),sizeof(Key::value_type)))return false;
   }
   return true;
  });
  if(!hit)return false;
  address=*hit;return true;
 }
 void Publish(const Key& key,std::uint64_t address,bool history=false)noexcept{addresses_.Publish(key,address,history);}
 void Invalidate()noexcept{addresses_.Invalidate();}
};
}
