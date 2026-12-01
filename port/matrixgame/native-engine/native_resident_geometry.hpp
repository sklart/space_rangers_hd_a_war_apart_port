// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "native_geometry_cache.hpp"
#include "native_gpu_upload_arena.hpp"
#include <cstring>

namespace srhd_awa::matrixgame::platform3g {
// Draws can borrow these addresses across frames and command-list boundaries.
// Reclaim the ranges only at a confirmed end-of-frame GPU completion.
template<class Block> class NativeResidentGeometry {
    NativeGpuUploadArena<Block> arena_;
    NativeGeometryCache cache_;
    bool full_{}, disabled_{};
    std::uint64_t hit_bytes_{},missed_bytes_{};
    unsigned low_reuse_frames_{};
    static constexpr std::uint64_t Alignment=256, EntryLimit=256*1024;
    static constexpr std::uint64_t SmallMinimum=768, SmallBudget=1024*1024;
    struct SmallCandidate {NativeGeometryCache::Key key{};std::uint64_t last_frame{};bool valid{};};
    struct SmallMeshes {
        std::array<SmallCandidate,NativeGeometryCache::Slots> candidates{};
        NativeGeometryCache cache{false};
    };
    std::unique_ptr<SmallMeshes> small_meshes_;
    std::uint64_t frame_{},small_bytes_{};
    static constexpr std::uint64_t Align(std::uint64_t bytes,std::uint64_t alignment=Alignment)noexcept{
        return (bytes+alignment-1)&~(alignment-1);
    }
    bool RepeatedSmallMesh(const NativeGeometryCache::Key& key,std::size_t slot,std::uint64_t bytes)noexcept{
        if(!small_meshes_ || bytes>SmallBudget-small_bytes_)return false;
        auto& candidate=small_meshes_->candidates[slot];
        const auto age=frame_-candidate.last_frame;
        const bool repeated=candidate.valid && candidate.key==key && age>0 && age<=8;
        candidate={key,frame_,true};
        return repeated;
    }
    const NativeGeometryCache::Binding* FindBinding(const NativeGeometryCache::Key& key,std::size_t slot)const noexcept{
        if(const auto* binding=cache_.FindAt(key,slot))return binding;
        return small_meshes_?small_meshes_->cache.FindAt(key,slot):nullptr;
    }
public:
    explicit NativeResidentGeometry(bool associative=false,bool repeated_small_meshes=false)noexcept:cache_(associative){
        if(repeated_small_meshes)small_meshes_.reset(new(std::nothrow) SmallMeshes{});
    }
    const NativeGeometryCache::Binding* Find(const NativeGeometryCache::Key& key)noexcept{
        return FindAt(key,NativeGeometryCache::Index(key));
    }
    const NativeGeometryCache::Binding* FindAt(const NativeGeometryCache::Key& key,std::size_t slot)noexcept{
        const auto* binding=FindBinding(key,slot);
        if(binding)hit_bytes_+=binding->vertex_bytes;
        return binding;
    }
    template<class Factory>
    const NativeGeometryCache::Binding* Upload(const NativeGeometryCache::Key& key,
        std::span<const std::byte> vertices,std::span<const std::byte> indices,Factory&& factory,unsigned packed_stride=0){
        return UploadWritten(key,vertices.size(),indices,std::forward<Factory>(factory),packed_stride,[vertices](std::byte* destination){
            std::memcpy(destination,vertices.data(),vertices.size());
        });
    }
    template<class Factory,class WriteVertices>
    const NativeGeometryCache::Binding* UploadWritten(const NativeGeometryCache::Key& key,std::size_t vertex_bytes,
        std::span<const std::byte> indices,Factory&& factory,unsigned packed_stride,WriteVertices&& write_vertices,
        bool compact_sections=false){
        const auto slot=NativeGeometryCache::Index(key);
        if(const auto* existing=FindBinding(key,slot))return existing;
        if(disabled_ || !vertex_bytes || vertex_bytes>EntryLimit || indices.size()>EntryLimit)
            return nullptr;
        const auto legacy_bytes=Align(vertex_bytes)+Align(indices.size());
        const auto index_offset=Align(vertex_bytes,compact_sections?32:Alignment);
        const auto bytes=Align(index_offset+indices.size());
        const bool small=legacy_bytes<(packed_stride?3072u:4096u);
        if(bytes>EntryLimit || (small && (legacy_bytes<SmallMinimum || !RepeatedSmallMesh(key,slot,bytes))))return nullptr;
        if(!arena_.HasBlock()){
            try{arena_.Ensure(bytes,NativeArenaLargeBytes,std::forward<Factory>(factory));}
            catch(const std::bad_alloc&){disabled_=true;return nullptr;}
        }
        if(full_ || !arena_.Fits(bytes)){
            if(!small){full_=true;missed_bytes_+=vertex_bytes;}
            return nullptr;
        }
        const auto slice=arena_.Append(bytes,Alignment);
        write_vertices(slice.cpu);
        if(!indices.empty())std::memcpy(slice.cpu+index_offset,indices.data(),indices.size());
        auto& table=small?small_meshes_->cache:cache_;
        table.PublishAt(key,slot,{slice.gpu,indices.empty()?0:slice.gpu+index_offset,vertex_bytes,packed_stride,small});
        if(small)small_bytes_+=bytes;
        return table.FindAt(key,slot);
    }
    void FrameCompleted()noexcept{
        ++frame_;
        // Keep a useful working set even when the fixed arena is full. A
        // sustained change of scene can replace it at a completed frame.
        if(full_ && missed_bytes_ && hit_bytes_<missed_bytes_/2){
            if(++low_reuse_frames_==4){
                cache_.Invalidate();
                if(small_meshes_)small_meshes_->cache.Invalidate();
                arena_.Rewind();full_=false;low_reuse_frames_=0;small_bytes_=0;
            }
        }else low_reuse_frames_=0;
        hit_bytes_=missed_bytes_=0;
    }
};
}
