// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace srhd_awa::matrixgame::platform3g {
// Addresses belong to the current upload arena. Buffer IDs and write versions
// distinguish unrelated allocations and all subsequent Map/Unmap publications.
class NativeGeometryCache {
public:
    struct Key {
        std::array<std::uint64_t,4> source; // vertex ID/version, index ID/version
        std::uint32_t offset,stride,layout,base,minimum,vertices,first_index,elements;
        bool operator==(const Key&)const=default;
    };
    struct Binding {
        std::uint64_t vertices,indices,vertex_bytes;
        unsigned packed_stride{};
        bool small_resident{};
        std::uint16_t cache_slot{};
    };
    static constexpr std::size_t Slots=1024;
    static std::size_t Index(const Key& key)noexcept{
        std::uint64_t hash=14695981039346656037ull;
        for(auto word:key.source)hash=(hash^word)*1099511628211ull;
        for(auto word:{key.offset,key.stride,key.layout,key.base,key.minimum,key.vertices,key.first_index,key.elements})
            hash=(hash^word)*1099511628211ull;
        return (hash^(hash>>32))&(Slots-1);
    }
private:
    struct Entry {Key key;Binding binding;std::uint64_t epoch;};
    struct Alternate {
        std::array<Entry,Slots> entries{};
        std::array<bool,Slots> replace_primary{};
    };
    std::array<Entry,Slots> entries_{};
    std::unique_ptr<Alternate> alternate_;
    std::uint64_t epoch_{1};
public:
    explicit NativeGeometryCache(bool associative=false)noexcept{
        if(associative)alternate_.reset(new(std::nothrow) Alternate);
    }
    const Binding* Find(const Key& key)const noexcept{
        return FindAt(key,Index(key));
    }
    const Binding* FindAt(const Key& key,std::size_t index)const noexcept{
        const auto& first=entries_[index];
        if(first.epoch==epoch_ && first.key==key)return &first.binding;
        if(!alternate_)return nullptr;
        const auto& second=alternate_->entries[index];
        return second.epoch==epoch_ && second.key==key?&second.binding:nullptr;
    }
    void Publish(const Key& key,Binding binding)noexcept{
        PublishAt(key,Index(key),binding);
    }
    void PublishAt(const Key& key,std::size_t index,Binding binding)noexcept{
        binding.cache_slot=static_cast<std::uint16_t>(index);
        auto& first=entries_[index];
        if(!alternate_ || first.epoch!=epoch_ || first.key==key){
            first={key,binding,epoch_};
            return;
        }
        auto& second=alternate_->entries[index];
        if(second.epoch!=epoch_ || second.key==key){
            second={key,binding,epoch_};
            alternate_->replace_primary[index]=true;
            return;
        }
        auto& replace_primary=alternate_->replace_primary[index];
        (replace_primary?first:second)={key,binding,epoch_};
        replace_primary=!replace_primary;
    }
    void Invalidate()noexcept{
        if(++epoch_==0){
            for(auto& entry:entries_)entry.epoch=0;
            if(alternate_)for(auto& entry:alternate_->entries)entry.epoch=0;
            epoch_=1;
        }
    }
};

// CPU snapshots are independent of GPU batches. A lease keeps a hit alive
// while callbacks at a draw boundary can evict or replace its cache slot.
template<class Vertex> class NativeDecodedGeometryCache {
    using Key=NativeGeometryCache::Key;
    using Vertices=std::vector<Vertex>;
    struct Entry {Key key{};std::shared_ptr<const Vertices> vertices;};
    struct RangeAlias {Key range{},draw{};bool valid{};};
    using Entries=std::array<Entry,NativeGeometryCache::Slots>;
    struct Alternate {
        Entries entries{};
        mutable std::array<bool,NativeGeometryCache::Slots> replace_primary{};
    };
    using RangeAliases=std::array<RangeAlias,NativeGeometryCache::Slots>;
    Entries entries_{};
    std::unique_ptr<Alternate> alternate_;
    std::unique_ptr<RangeAliases> range_aliases_;
    std::size_t bytes_{},eviction_{};
    void Discard(Entry& entry)noexcept{
        if(!entry.vertices)return;
        bytes_-=entry.vertices->size()*sizeof(Vertex);
        entry.vertices.reset();
    }
    Entry& Victim(std::size_t index) noexcept {
        auto& first=entries_[index];
        if(!alternate_ || !first.vertices)return first;
        auto& second=alternate_->entries[index];
        if(!second.vertices)return second;
        return alternate_->replace_primary[index]?first:second;
    }
    void EvictOne() noexcept {
        if(!alternate_){Discard(entries_[eviction_++%entries_.size()]);return;}
        const auto index=(eviction_/2)%entries_.size();
        auto& entry=(eviction_++%2)?alternate_->entries[index]:entries_[index];
        Discard(entry);
    }
public:
    explicit NativeDecodedGeometryCache(bool reuse_ranges=false,bool associative=false)noexcept{
        if(reuse_ranges)range_aliases_.reset(new(std::nothrow) RangeAliases{});
        if(associative)alternate_.reset(new(std::nothrow) Alternate{});
    }
    static constexpr std::size_t Budget=16*1024*1024,EntryLimit=256*1024;
    std::shared_ptr<const Vertices> Find(const Key& key)const noexcept{
        const auto index=NativeGeometryCache::Index(key);
        const auto& first=entries_[index];
        if(first.vertices && first.key==key){
            if(alternate_)alternate_->replace_primary[index]=false;
            return first.vertices;
        }
        if(alternate_){
            const auto& second=alternate_->entries[index];
            if(second.vertices && second.key==key){alternate_->replace_primary[index]=true;return second.vertices;}
        }
        return {};
    }
    std::shared_ptr<const Vertices> FindRange(const Key& range)const noexcept{
        if(!range_aliases_)return {};
        const auto& alias=(*range_aliases_)[NativeGeometryCache::Index(range)];
        return alias.valid && alias.range==range?Find(alias.draw):nullptr;
    }
    // The draw snapshot must contain every vertex in the named range.
    // Keeping only keys here preserves the backing cache's byte budget.
    void PublishRange(const Key& range,const Key& draw)noexcept{
        if(range_aliases_ && Find(draw))
            (*range_aliases_)[NativeGeometryCache::Index(range)]={range,draw,true};
    }
    void Publish(const Key& key,std::span<const Vertex> vertices){
        if(vertices.empty() || vertices.size_bytes()>EntryLimit || Find(key))return;
        const auto index=NativeGeometryCache::Index(key);
        auto& entry=Victim(index);
        std::shared_ptr<const Vertices> snapshot;
        try{snapshot=std::make_shared<const Vertices>(vertices.begin(),vertices.end());}
        catch(const std::bad_alloc&){return;}
        Discard(entry);
        while(bytes_>Budget-vertices.size_bytes())EvictOne();
        bytes_+=vertices.size_bytes();
        entry={key,std::move(snapshot)};
        if(alternate_)alternate_->replace_primary[index]=&entry!=&entries_[index];
    }
    std::size_t Bytes()const noexcept{return bytes_;}
};
}
