#include "native_target_owners.hpp"
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>

using srhd_awa::matrixgame::platform3g::ReserveTargetOwners;
using srhd_awa::matrixgame::platform3g::NativePrimaryTargetBinding;

struct Pressure {
    std::size_t size() const { return 16; }
    std::size_t capacity() const { return 16; }
    std::size_t max_size() const { return 1024; }
    void reserve(std::size_t count) {
        requests.push_back(count);
        if(count>18 || reject_all)throw std::bad_alloc();
    }
    std::vector<std::size_t> requests;
    bool reject_all{};
};

int main(){
    NativePrimaryTargetBinding binding;
    auto color=std::make_shared<unsigned>(1),depth=std::make_shared<unsigned>(2);
    const auto* color_id=color.get();
    const auto* depth_id=depth.get();
    assert(!binding.Matches(color_id,depth_id,0));
    std::vector<std::shared_ptr<unsigned>> list{color,depth};
    binding.Bound(color_id,depth_id,0);
    color.reset();depth.reset();
    assert(binding.Matches(color_id,depth_id,0));
    assert(!binding.Matches(color_id,depth_id,1));
    assert(!binding.Matches(color_id,nullptr,0));
    assert(!binding.Matches(depth_id,color_id,0));
    binding.Invalidate();
    assert(!binding.Matches(color_id,depth_id,0));
    list.clear();
    auto measure=[](bool growth){
        unsigned allocations=0;
        std::vector<std::shared_ptr<unsigned>> owners;
        auto value=std::make_shared<unsigned>(42);
        for(unsigned i=0;i<256;++i){
            const auto prior=owners.capacity();
            ReserveTargetOwners(owners,growth);
            allocations+=prior!=owners.capacity();
            assert(owners.capacity()-owners.size()>=2);
            owners.push_back(value);
            owners.push_back(value);
        }
        assert(value.use_count()==513);
        owners.clear();
        assert(value.use_count()==1);
        return allocations;
    };
    const auto exact=measure(false),grown=measure(true);
    assert(exact==256 && grown<24);
    Pressure pressure;
    ReserveTargetOwners(pressure,true);
    assert((pressure.requests==std::vector<std::size_t>{26,18}));
    pressure.reject_all=true;
    try { ReserveTargetOwners(pressure,true); assert(false); }
    catch(const std::bad_alloc&){assert(pressure.requests.back()==18);}
    std::printf("target owner capacity changes %u -> %u; exact fallback and owner retirement PASS\n",exact,grown);
}
