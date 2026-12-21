// SPDX-License-Identifier: GPL-2.0-or-later
#include "native_deferred_batch.hpp"
#include "native_draw_visibility.hpp"
#include "native_early_submission.hpp"
#include "native_target_owners.hpp"
#include "native_geometry_cache.hpp"
#include "native_draw_upload.hpp"
#include "material_uniform_packet.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <memory>
#include <new>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {
struct Packet {
    std::array<unsigned,64> commands{};
    std::array<unsigned,256> upload{};
    std::shared_ptr<int> image;
};
using Slot = std::unique_ptr<Packet>;

struct CapturedDraw {
    std::string row;
    std::optional<srhd_awa::matrixgame::platform3g::NativeGeometryCache::Key> geometry;
    std::uint64_t upload_bytes;
    std::uint64_t vertex_bytes;
    std::uint64_t target;
};

std::uint64_t Number(const std::string& field) {
    std::uint64_t number{};
    const auto end=field.data()+field.size();
    const auto result=std::from_chars(field.data(),end,number);
    assert(result.ec==std::errc{} && result.ptr==end);
    return number;
}

std::vector<CapturedDraw> Read(const char* path) {
    using srhd_awa::matrixgame::platform3g::NativeDrawUpload;
    using srhd_awa::matrixgame::platform3g::NativeGeometryCache;
    std::ifstream input(path);
    std::string line;
    assert(std::getline(input,line) && line.starts_with("state,topology,indexed,primitives,stride,fvf,target,index_format,vb,"));
    std::vector<CapturedDraw> capture;
    while(std::getline(input,line)){
        std::istringstream row(line);
        std::array<std::string,17> fields;
        for(auto& field:fields)assert(std::getline(row,field,','));
        const auto topology=Number(fields[1]), indexed=Number(fields[2]), primitives=Number(fields[3]);
        assert(topology>=1 && topology<=6 && indexed<=1 && primitives);
        const std::array elements{primitives,primitives*2,primitives+1,primitives*3,primitives+2,primitives+2};
        const auto vertices=indexed?Number(fields[15]):elements[topology-1];
        const auto index_bytes=indexed?elements[topology-1]*(Number(fields[7])==101?2:4):0;
        // Upper bound for published draw slices. Every draw reserves a sampler
        // set in the model; actual arena allocation uses its descriptor cache.
        const auto bytes=NativeDrawUpload::PlanArena(vertices*192,index_bytes,true).bytes;
        CapturedDraw draw{line,{},bytes,vertices*192,Number(fields[6])};
        if(indexed){
            std::int32_t base{};
            const auto end=fields[13].data()+fields[13].size();
            const auto result=std::from_chars(fields[13].data(),end,base);
            assert(result.ec==std::errc{} && result.ptr==end);
            draw.geometry.emplace(NativeGeometryCache::Key{
                {Number(fields[8]),Number(fields[9]),Number(fields[10]),Number(fields[11])},
                std::uint32_t(Number(fields[12])),std::uint32_t(Number(fields[4])),std::uint32_t(Number(fields[5])),std::uint32_t(base),
                std::uint32_t(Number(fields[14])),std::uint32_t(vertices),std::uint32_t(Number(fields[16])),std::uint32_t(elements[topology-1])});
            assert(draw.geometry->source[0] && draw.geometry->source[2]);
        }
        capture.push_back(std::move(draw));
    }
    assert(!capture.empty());
    return capture;
}

void Replay(const std::vector<CapturedDraw>& capture, unsigned draw_limit, bool asynchronous,bool early=false,
            bool associative=false,bool opportunistic=false,unsigned offscreen_draws=0) {
    using srhd_awa::matrixgame::platform3g::NativeDeferredBatch;
    using srhd_awa::matrixgame::platform3g::NativeDrawVisibility;
    using srhd_awa::matrixgame::platform3g::NativeDrawUpload;
    using srhd_awa::matrixgame::platform3g::NativeGeometryCache;
    using Batch=std::vector<const CapturedDraw*>;
    NativeDeferredBatch<std::unique_ptr<Batch>> deferred;
    auto recording=std::make_unique<Batch>();
    NativeDrawVisibility visibility;
    NativeGeometryCache geometry(associative);
    srhd_awa::matrixgame::platform3g::NativeEarlySubmission policy;
    srhd_awa::matrixgame::platform3g::NativePrimaryTargetBinding target_binding;
    const int color=1,depth=2;
    policy.Presented(offscreen_draws?2807:capture.size());
    std::uint64_t bytes{};
    std::uint64_t uploaded{},reused{};
    std::size_t expected{},submits{},draw_l2{},draw_id{},first_submit{},early_after_prefix{},target_hits{};
    auto consume=[&](const Batch& submitted) noexcept {
        for(const auto* draw:submitted)assert(draw==&capture[expected++]);
    };
    auto retire=[&](std::unique_ptr<Batch>& submitted) noexcept {
        consume(*submitted);
        submitted->clear();
    };
    auto submit=[&](bool force_sync=false){
        assert(!recording->empty());
        if(!submits)first_submit=recording->size();
        ++submits;
        if(asynchronous && !force_sync){
            deferred.RetireCompleted(retire);
            assert(deferred.PrepareSpare([](auto& spare){if(!spare)spare=std::make_unique<Batch>();return spare->empty();}));
            deferred.SubmitBatch(recording,[]{});
        }else{
            consume(*recording);
            recording->clear();
        }
        visibility.Reset();
        geometry.Invalidate();
        target_binding.Invalidate();
        bytes=0;
    };
    constexpr std::uint64_t arena_bytes=8*1024*1024;
    const auto borrowed_bytes=NativeDrawUpload::PlanArena(0,0,true,true,false,true).bytes;
    for(const auto& draw:capture){
        assert(draw.upload_bytes<=arena_bytes);
        if(offscreen_draws && draw_id==offscreen_draws)submit(true);
        const auto* cached=asynchronous && draw.geometry?geometry.Find(*draw.geometry):nullptr;
        auto draw_bytes=cached?borrowed_bytes:draw.upload_bytes;
        const bool required=recording->size()>=draw_limit || bytes+draw_bytes>arena_bytes;
        const bool optional=!required && opportunistic && !cached && draw_id>=offscreen_draws &&
            policy.Opportunistic(recording->size(),draw_id-offscreen_draws,deferred.Pending());
        if(optional){
            early_after_prefix=draw_id;
            policy.Attempt();
        }
        if(required || optional || (early && !opportunistic && !submits && policy.Ready(recording->size()))){
            submit();
            cached=nullptr;draw_bytes=draw.upload_bytes;
        }
        if(cached){
            assert(cached->vertices/4096<draw_id+1 && cached->vertex_bytes==draw.vertex_bytes);
            ++reused;
        }else if(asynchronous && draw.geometry){
            const auto vertex=(draw_id+1)*4096;
            geometry.Publish(*draw.geometry,{vertex,vertex+128,draw.vertex_bytes});
        }
        if(asynchronous && submits>unsigned(offscreen_draws!=0))assert(deferred.Pending());
        if(draw.target==1 && draw_id>=offscreen_draws){
            if(target_binding.Matches(&color,&depth,0))++target_hits;
            else target_binding.Bound(&color,&depth,0);
        }else target_binding.Invalidate();
        recording->push_back(&draw);
        bytes+=draw_bytes;
        uploaded+=draw_bytes;
        ++draw_id;
        draw_l2+=visibility.InvalidateL2(asynchronous);
    }
    submit();
    deferred.RetireCompleted(retire);
    assert(expected==capture.size() && draw_l2==(asynchronous?submits:capture.size()));
    if(early && !offscreen_draws && !opportunistic && capture.size()>=640)assert(first_submit<=512);
    std::printf("HAL_ORDER_REPLAY draws=%zu model_draw_limit=%u model_submits=%zu draw_l2=%zu arena_bytes=%llu geometry_reuses=%llu async=%u early=%u first_submit=%zu associative=%u opportunistic=%u offscreen_prefix=%u optional_at=%zu primary_target_hits=%zu\n",
        capture.size(),draw_limit,submits,draw_l2,static_cast<unsigned long long>(uploaded),
        static_cast<unsigned long long>(reused),unsigned(asynchronous),unsigned(early),first_submit,unsigned(associative),
        unsigned(opportunistic),offscreen_draws,early_after_prefix,target_hits);
}
}

int main(int argc,char** argv) {
    using srhd_awa::matrixgame::platform3g::NativeDeferredBatch;
    using srhd_awa::matrixgame::platform3g::NativeDrawVisibility;
    {
        srhd_awa::matrixgame::platform3g::NativeEarlySubmission policy;
        assert(!policy.Ready(1000));
        policy.Presented(639);assert(!policy.Ready(1000));
        policy.Presented(640);assert(!policy.Ready(255) && policy.Ready(256));
        policy.Presented(1080);assert(!policy.Ready(359) && policy.Ready(360));
        policy.Presented(2000);assert(!policy.Ready(511) && policy.Ready(512));
        assert(!policy.Opportunistic(383,450,false));
        assert(!policy.Opportunistic(420,383,false));
        assert(!policy.Opportunistic(420,420,true));
        assert(policy.Opportunistic(384,384,false));
        policy.Attempt();assert(!policy.Opportunistic(800,800,false));
        policy.BeginFrame();assert(policy.Opportunistic(384,384,false));
        policy.Reset();assert(!policy.Ready(1000));
        assert(!policy.Opportunistic(1000,767,false));
        assert(policy.Opportunistic(768,768,false));
        for(unsigned n=0;n<3;++n)policy.Presented(1000,14500);
        assert(policy.EarlierOnGpuWait());
        assert(!policy.Opportunistic(199,200,false) && policy.Opportunistic(200,200,false));
        assert(!policy.Opportunistic(200,200,true));
        policy.Attempt();assert(!policy.Opportunistic(1000,1000,false));
        policy.BeginFrame();policy.Presented(1000,7000);
        assert(!policy.EarlierOnGpuWait() && !policy.Opportunistic(200,200,false));
        assert(policy.Opportunistic(333,333,false));
    }
    NativeDrawVisibility visibility;
    for (int batch = 0; batch < 4; ++batch) {
        visibility.Reset();
        for (int draw = 0; draw < 1300; ++draw) assert(visibility.InvalidateL2(true) == (draw == 0));
    }
    visibility.Reset();
    assert(visibility.InvalidateL2(false));
    assert(visibility.InvalidateL2(false));
    assert(!visibility.InvalidateL2(true));
    {
        using srhd_awa::matrixgame::platform3g::NativeGeometryCache;
        NativeGeometryCache geometry;
        const NativeGeometryCache::Key key{{73,8,94,2},0,32,0x112,77,0,30,130,44};
        assert(!geometry.Find(key));
        geometry.Publish(key,{0x1000,0x2000,30*192});
        assert(geometry.Find(key)->vertices==0x1000 && geometry.Find(key)->indices==0x2000);
        for(std::size_t i=0;i<key.source.size();++i){
            auto changed=key;++changed.source[i];
            assert(!geometry.Find(changed));
        }
        auto changed=key;++changed.layout;
        assert(!geometry.Find(changed));
        changed=key;++changed.first_index;
        assert(!geometry.Find(changed));
        changed=key;++changed.base;
        assert(!geometry.Find(changed));
        geometry.Invalidate();
        assert(!geometry.Find(key));
        NativeGeometryCache associative(true);
        auto second=key;
        do{++second.source[1];}while(NativeGeometryCache::Index(second)!=NativeGeometryCache::Index(key));
        auto third=second;
        do{++third.source[1];}while(NativeGeometryCache::Index(third)!=NativeGeometryCache::Index(key));
        associative.Publish(key,{0x1000,0x2000,720,72});
        associative.Publish(second,{0x3000,0x4000,800,80});
        assert(associative.Find(key)->packed_stride==72 && associative.Find(second)->packed_stride==80);
        associative.Publish(second,{0x5000,0x6000,800,80});
        assert(associative.Find(key) && associative.Find(second)->vertices==0x5000);
        associative.Publish(third,{0x7000,0x8000,800,80});
        assert(!associative.Find(key) && associative.Find(second) && associative.Find(third));
        associative.Invalidate();
        assert(!associative.Find(second) && !associative.Find(third));
    }
    {
        using namespace srhd_awa::matrixgame::platform3g;
        NativeDecodedGeometryCache<unsigned> cache(true);
        const NativeGeometryCache::Key key{{73,8,94,2},0,32,0x112,77,0,30,130,44};
        std::array source{1u,2u,3u};
        cache.Publish(key,source);
        auto pinned=cache.Find(key);
        auto range=key;
        range.source[2]=range.source[3]=0;range.first_index=range.elements=0;range.base=0;
        cache.PublishRange(range,key);
        assert(cache.FindRange(range)==pinned && cache.Bytes()==sizeof(source));
        auto changed_range=range;
        ++changed_range.source[1];
        assert(!cache.FindRange(changed_range));
        changed_range=range;
        ++changed_range.vertices;
        assert(!cache.FindRange(changed_range));
        source[0]=99;
        assert(pinned && (*pinned)[0]==1 && cache.Bytes()==sizeof(source));
        for(auto changed:key.source){
            auto modified=key;
            modified.source[0]=changed+1;
            assert(!cache.Find(modified));
        }
        auto collision=key;
        do{++collision.source[1];}
        while(NativeGeometryCache::Index(collision)!=NativeGeometryCache::Index(key));
        cache.Publish(collision,source);
        assert(!cache.Find(key) && (*pinned)[0]==1 && (*cache.Find(collision))[0]==99);
        assert(!cache.FindRange(range) && (*pinned)[0]==1);
        std::vector<unsigned> large(cache.EntryLimit/sizeof(unsigned));
        for(unsigned i=1;i<100;++i){
            auto candidate=key;candidate.source[0]=i+100;
            cache.Publish(candidate,large);
            assert(cache.Bytes()<=cache.Budget && cache.Find(candidate));
        }
        large.push_back(0);
        cache.Publish(key,large);
        assert(!cache.Find(key));
    }
    {
        using namespace srhd_awa::matrixgame::platform3g;
        NativeDecodedGeometryCache<unsigned> cache(true,true);
        NativeGeometryCache::Key first{{1,1,7,1},0,32,0x112,0,0,32,0,64};
        auto second=first,third=first;
        do{++second.source[0];}while(NativeGeometryCache::Index(second)!=NativeGeometryCache::Index(first));
        third=second;
        do{++third.source[0];}while(NativeGeometryCache::Index(third)!=NativeGeometryCache::Index(first));
        const std::array a{1u,2u},b{3u,4u},c{5u,6u};
        cache.Publish(first,a);cache.Publish(second,b);
        auto second_lease=cache.Find(second);
        assert(cache.Find(first) && second_lease && cache.Bytes()==sizeof(a)+sizeof(b));
        auto range=first;range.source[2]=range.source[3]=0;range.first_index=range.elements=0;
        cache.PublishRange(range,first);
        cache.Publish(third,c);
        assert(cache.Find(first) && !cache.Find(second) && cache.Find(third));
        assert(cache.FindRange(range) && (*second_lease)[0]==3);
        auto changed=first;++changed.source[1];assert(!cache.Find(changed));
        std::vector<unsigned> large(cache.EntryLimit/sizeof(unsigned));
        for(unsigned n=0;n<200;++n){
            auto key=first;key.source[0]=10000+n;cache.Publish(key,large);
            assert(cache.Bytes()<=cache.Budget && cache.Find(key));
        }
        std::puts("DECODED_GEOMETRY_ASSOCIATIVE two-way retention, versioning, alias, budget PASS");
    }
    {
        using namespace srhd_awa::matrixgame::materials;
        const Uniforms material;
        const PixelFogUniforms fog;
        VertexUniforms vertex;
        vertex.clip[0]=-2.0f;
        vertex.camera[3]=17.0f;
        std::array<std::byte,uniform_packet::MinimumBytes> full;
        std::array<std::byte,uniform_packet::VertexBytes> split;
        full.fill(std::byte{0xAF});split.fill(std::byte{0x0D});
        uniform_packet::Write(full,material,&vertex,fog,2);
        uniform_packet::WriteVertex(split,vertex);
        assert(std::equal(split.begin(),split.end(),full.begin()+uniform_packet::VertexOffset));
        const uniform_packet::Fragment key(material,fog,2,false);
        std::array<std::byte,uniform_packet::VertexOffset> only_fragment;
        only_fragment.fill(std::byte{0xBF});
        uniform_packet::WriteFragment(only_fragment,key);
        assert(std::equal(only_fragment.begin(),only_fragment.end(),full.begin()));
        assert(key==uniform_packet::Fragment(material,fog,2,false));
        assert(!(key==uniform_packet::Fragment(material,fog,1,false)));
        assert(!(key==uniform_packet::Fragment(material,fog,2,true)));
        auto changed_fog=fog;changed_fog.parameters[1]=5;
        assert(!(key==uniform_packet::Fragment(material,changed_fog,2,false)));
        using srhd_awa::matrixgame::platform3g::NativeDrawUpload;
        for(bool samplers:{true,false}){
            const auto baseline=NativeDrawUpload::PrepareArena(192,12,true,samplers,false);
            const auto optimized=NativeDrawUpload::PrepareArena(192,12,true,samplers,true);
            assert(baseline.layout().bytes-optimized.layout().bytes==uniform_packet::VertexOffset);
            assert(baseline.layout().uniforms==optimized.layout().uniforms);
            const auto borrowed=NativeDrawUpload::PrepareArena(0,0,true,samplers,true,true);
            assert(optimized.layout().bytes-borrowed.layout().bytes==512);
        }
    }
    NativeDeferredBatch<Slot> deferred;
    auto current = std::make_unique<Packet>();
    auto* original = current.get();
    const auto recycle = [](Slot& slot) noexcept { slot->image.reset(); };
    try {
        deferred.PrepareSpare([](Slot&) -> bool { throw std::bad_alloc(); });
        assert(false);
    } catch (const std::bad_alloc&) {}
    assert(!deferred.Pending() && current.get() == original);
    assert(deferred.PrepareSpare([](Slot& slot) { slot = std::make_unique<Packet>(); return true; }));
    for (unsigned frame = 1; frame <= 100; ++frame) {
        current->commands.fill(frame);
        current->upload.fill(2*frame);
        current->image = std::make_shared<int>(frame);
        std::weak_ptr<int> image = current->image;
        const Packet* submitted = current.get();
        deferred.SubmitBatch(current, [&] { assert(deferred.Pending()); });
        assert(submitted != current.get());
        current->commands.fill(0);
        current->upload.fill(0);
        assert(!deferred.PrepareSpare([](Slot&) { assert(false); return true; }));
        try {
            deferred.SubmitBatch(current, []{ assert(false); });
            assert(false);
        } catch (const std::logic_error&) {}
        // Delay completion until after recording into the other slot.
        for (const auto value : submitted->commands) assert(value == frame);
        for (const auto value : submitted->upload) assert(value == 2*frame);
        assert(!image.expired());
        deferred.RetireCompleted(recycle);
        assert(image.expired() && !deferred.Pending());
    }
    current->image = std::make_shared<int>(0);
    std::weak_ptr<int> image = current->image;
    try {
        deferred.SubmitBatch(current, []{ throw std::runtime_error("submit or signal failed"); });
        assert(false);
    } catch (const std::runtime_error&) {}
    assert(deferred.Pending() && !image.expired());
    // Recovery/abort can retire both slots after a successful whole-queue wait.
    deferred.RetireCompleted(recycle);
    deferred.RetireCompleted([](Slot&) noexcept { assert(false); });
    assert(image.expired());
    {
        NativeDeferredBatch<Slot> lost;
        assert(lost.PrepareSpare([](Slot& slot) { slot = std::make_unique<Packet>(); return true; }));
        current->image = std::make_shared<int>(1);
        image = current->image;
        lost.SubmitBatch(current, []{});
        assert(!image.expired()); // Failed completion: hold until channel teardown.
    }
    assert(image.expired());
    for(int i=1;i<argc;++i){
        const auto capture=Read(argv[i]);
        for(unsigned draw_limit:{64u,2048u}){
            Replay(capture,draw_limit,false);
            Replay(capture,draw_limit,true);
        }
        Replay(capture,2048,true,true);
        Replay(capture,2048,true,true,true);
        Replay(capture,2048,true,true,true,true);
        Replay(capture,2048,true,true,true,false,64);
        Replay(capture,2048,true,true,true,true,64);
    }
}
