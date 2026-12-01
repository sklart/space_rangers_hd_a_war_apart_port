// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <algorithm>
#include <cstddef>
#include <vector>
namespace srhd_awa::matrixgame::platform3g {
// Device-local CPU scratch. Nested draws get distinct buffers; oversized
// allocations are released at scope exit rather than retained indefinitely.
template<class T>class NativeVertexScratch {
    static constexpr std::size_t Slots=2,RetainElements=4096;
    struct Slot{std::vector<T> values;bool in_use{};};
    std::array<Slot,Slots> slots_{};
public:
    enum class Contents { Defaults, Overwrite, Retain };
    class Lease {
        Slot* slot_{};std::vector<T> fallback_;
        std::size_t reused_prefix_{};
    public:
        Lease(NativeVertexScratch& owner,std::size_t count,Contents contents=Contents::Defaults){
            for(auto& slot:owner.slots_)if(!slot.in_use){slot_=&slot;slot.in_use=true;break;}
            auto& values=Values();
            try{
                if(contents==Contents::Defaults)values.assign(count,T{});
                else if(contents==Contents::Overwrite)values.resize(count);
                else{
                    reused_prefix_=std::min(count,values.size());
                    if(values.size()<count)values.resize(count);
                }
            }catch(...){if(slot_)slot_->in_use=false;throw;}
        }
        Lease(const Lease&)=delete;Lease& operator=(const Lease&)=delete;
        Lease(Lease&&)=delete;Lease& operator=(Lease&&)=delete;
        ~Lease(){if(slot_){if(slot_->values.capacity()>RetainElements)std::vector<T>{}.swap(slot_->values);slot_->in_use=false;}}
        std::vector<T>& Values()noexcept{return slot_?slot_->values:fallback_;}
        std::size_t ReusedPrefix()const noexcept{return reused_prefix_;}
    };
    Lease Acquire(std::size_t count){return Lease(*this,count);}
    // The caller must overwrite every element before reading or publishing it.
    Lease AcquireForOverwrite(std::size_t count){return Lease(*this,count,Contents::Overwrite);}
    // For indexed draws that overwrite referenced vertices and reset holes in
    // the reused prefix. The caller works on the first count elements only.
    Lease AcquireForIndexed(std::size_t count,bool reuse){
        return Lease(*this,count,reuse?Contents::Retain:Contents::Defaults);
    }
};
}
