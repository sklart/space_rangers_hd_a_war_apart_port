// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <new>

namespace srhd_awa::matrixgame::platform3g {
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
