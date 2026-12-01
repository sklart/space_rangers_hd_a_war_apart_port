// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <new>

namespace srhd_awa::matrixgame::platform3g {
// Identities belong to the current command list. Its target owners keep
// both objects alive, so address reuse cannot make a different pair match.
class NativePrimaryTargetBinding {
    const void* color_{};
    const void* depth_{};
    int slot_{-1};
public:
    bool Matches(const void* color,const void* depth,int slot)const noexcept{
        return color && depth && slot>=0 && slot_==slot && color_==color && depth_==depth;
    }
    void Bound(const void* color,const void* depth,int slot)noexcept{
        color_=color;depth_=depth;slot_=slot;
    }
    void Invalidate()noexcept{slot_=-1;}
};

// Reserve both slots before publishing owners or GPU commands.
template<class Owners> void ReserveTargetOwners(Owners& owners,bool grow){
    const auto need=owners.size()+2;
    if(need<=owners.capacity())return;
    if(grow && need<=owners.max_size()){
        const auto extra=std::min({owners.capacity()/2,owners.max_size()-need,decltype(need)(256)});
        if(extra){
            try{owners.reserve(need+extra);return;}
            catch(const std::bad_alloc&){ /* Retry the minimum on allocator pressure. */ }
        }
    }
    owners.reserve(need);
}
}
