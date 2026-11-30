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
    static constexpr std::uint64_t Align(std::uint64_t bytes)noexcept{
        return (bytes+Alignment-1)&~(Alignment-1);
    }
public:
    explicit NativeResidentGeometry(bool associative=false)noexcept:cache_(associative){}
    const NativeGeometryCache::Binding* Find(const NativeGeometryCache::Key& key)noexcept{
        const auto* binding=cache_.Find(key);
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
        std::span<const std::byte> indices,Factory&& factory,unsigned packed_stride,WriteVertices&& write_vertices){
        if(const auto* existing=cache_.Find(key))return existing;
        if(disabled_ || !vertex_bytes || vertex_bytes>EntryLimit || indices.size()>EntryLimit)
            return nullptr;
        const auto index_offset=Align(vertex_bytes);
        const auto bytes=index_offset+Align(indices.size());
        if(bytes<(packed_stride?3072u:4096u) || bytes>EntryLimit)return nullptr;
        if(!arena_.HasBlock()){
            try{arena_.Ensure(bytes,NativeArenaLargeBytes,std::forward<Factory>(factory));}
            catch(const std::bad_alloc&){disabled_=true;return nullptr;}
        }
        if(full_ || !arena_.Fits(bytes)){
            full_=true;missed_bytes_+=vertex_bytes;return nullptr;
        }
        const auto slice=arena_.Append(bytes,Alignment);
        write_vertices(slice.cpu);
        if(!indices.empty())std::memcpy(slice.cpu+index_offset,indices.data(),indices.size());
        cache_.Publish(key,{slice.gpu,indices.empty()?0:slice.gpu+index_offset,vertex_bytes,packed_stride});
        return cache_.Find(key);
    }
    void FrameCompleted()noexcept{
        // Keep a useful working set even when the fixed arena is full. A
        // sustained change of scene can replace it at a completed frame.
        if(full_ && missed_bytes_ && hit_bytes_<missed_bytes_/2){
            if(++low_reuse_frames_==4){
                cache_.Invalidate();arena_.Rewind();full_=false;low_reuse_frames_=0;
            }
        }else low_reuse_frames_=0;
        hit_bytes_=missed_bytes_=0;
    }
};
}
