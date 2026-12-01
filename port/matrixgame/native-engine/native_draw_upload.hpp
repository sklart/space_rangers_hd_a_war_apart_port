// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <deko3d.hpp>
#include <cstring>
#include <limits>
#include <new>
#include <span>
#include <stdexcept>
#include <utility>
namespace srhd_awa::matrixgame::platform3g {
// One owned GPU block per draw for the former independent vertex/index and
// descriptor blocks. Preserve page-sized slices, their budget and SDK alignment.
// A trailing page can also carry the uniforms. Image owners stay in DrawPacket.
class NativeDrawUpload {
public:
    static constexpr unsigned Slots=8;
    static constexpr unsigned UniformBytes=DK_MEMBLOCK_ALIGNMENT;
    static constexpr unsigned ArenaUniformBytes=8*DK_UNIFORM_BUF_ALIGNMENT;
    static constexpr unsigned ArenaVertexUniformBytes=6*DK_UNIFORM_BUF_ALIGNMENT;
    static constexpr unsigned ArenaFragmentUniformBytes=2*DK_UNIFORM_BUF_ALIGNMENT;
    static constexpr unsigned ArenaSliceAlignment=DK_UNIFORM_BUF_ALIGNMENT;
    // Both supported index formats fit within this conservative alignment.
    static constexpr unsigned PackedIndexAlignment=32;
    struct Layout {
        std::uint32_t vertices{},indices{},samplers{},images{},bytes{},uniforms{};
        bool operator==(const Layout&)const=default;
    };
    static Layout Plan(std::uint64_t vertex_bytes,std::uint64_t index_bytes,bool with_uniforms=false){
        auto align=[](std::uint64_t bytes){
            if(!bytes || bytes>UINT32_MAX-(DK_MEMBLOCK_ALIGNMENT-1))throw std::length_error("native draw upload extent");
            return (bytes+DK_MEMBLOCK_ALIGNMENT-1)&~std::uint64_t(DK_MEMBLOCK_ALIGNMENT-1);
        };
        const auto indices=align(vertex_bytes);
        const auto samplers=indices+(index_bytes?align(index_bytes):0);
        const auto images=samplers+align(Slots*sizeof(DkSamplerDescriptor));
        const auto end_images=images+align(Slots*sizeof(DkImageDescriptor));
        const auto bytes=end_images+(with_uniforms?UniformBytes:0);
        if(bytes>UINT32_MAX)throw std::length_error("native draw upload block extent");
        return {0,std::uint32_t(indices),std::uint32_t(samplers),std::uint32_t(images),std::uint32_t(bytes),
            with_uniforms?std::uint32_t(end_images):0};
    }
    // An arena is already backed by one page-aligned SDK block. Its internal
    // resources need 256-byte alignment, not a separate 4 KiB page each.
    static Layout PlanArena(std::uint64_t vertex_bytes,std::uint64_t index_bytes,bool with_uniforms=false,bool with_samplers=true,bool vertex_only=false,bool borrow_geometry=false,
        bool with_images=true,bool fragment_only=false,bool packed_sections=false,unsigned image_slots=Slots){
        if((borrow_geometry?vertex_bytes || index_bytes:!vertex_bytes) || vertex_bytes>UINT32_MAX || index_bytes>UINT32_MAX)
            throw std::length_error("native arena upload extent");
        constexpr std::uint64_t unit=DK_UNIFORM_BUF_ALIGNMENT;
        const auto align=[](std::uint64_t n,std::uint64_t a){return (n+a-1)&~(a-1);};
        const auto indices=align(vertex_bytes,packed_sections?PackedIndexAlignment:unit);
        const auto samplers=align(indices+index_bytes,packed_sections?DK_SAMPLER_DESCRIPTOR_ALIGNMENT:unit);
        const auto images=align(samplers+(with_samplers?Slots*sizeof(DkSamplerDescriptor):0),packed_sections?DK_IMAGE_DESCRIPTOR_ALIGNMENT:unit);
        if(with_images && (!image_slots || image_slots>Slots))throw std::invalid_argument("native image descriptor count");
        const auto end_images=align(images+(with_images?image_slots*sizeof(DkImageDescriptor):0),unit);
        if(((vertex_only || fragment_only) && !with_uniforms) || (vertex_only && fragment_only))
            throw std::invalid_argument("invalid native split uniform upload");
        const auto uniform_bytes=with_uniforms?
            (vertex_only?ArenaVertexUniformBytes:fragment_only?ArenaFragmentUniformBytes:ArenaUniformBytes):0u;
        const auto bytes=align(end_images+uniform_bytes,ArenaSliceAlignment);
        if(bytes>UINT32_MAX)throw std::length_error("native arena upload block extent");
        return {0,std::uint32_t(indices),std::uint32_t(samplers),std::uint32_t(images),std::uint32_t(bytes),
                with_uniforms?std::uint32_t(end_images):0};
    }
    class ArenaPlan {
        friend class NativeDrawUpload;
        Layout layout_;std::uint64_t vertices_,indices_;unsigned uniforms_;bool samplers_;unsigned image_slots_;
        ArenaPlan(Layout layout,std::uint64_t vertices,std::uint64_t indices,unsigned uniforms,bool samplers,unsigned images)
            :layout_(layout),vertices_(vertices),indices_(indices),uniforms_(uniforms),samplers_(samplers),image_slots_(images){}
    public:
        const Layout& layout()const noexcept{return layout_;}
    };
    static ArenaPlan PrepareArena(std::uint64_t vertices,std::uint64_t indices,bool uniforms=false,bool samplers=true,bool vertex_only=false,bool borrow_geometry=false,
        bool images=true,bool fragment_only=false,bool packed_sections=false,unsigned image_slots=Slots){
        const auto layout=PlanArena(vertices,indices,uniforms,samplers,vertex_only,borrow_geometry,images,fragment_only,packed_sections,image_slots);
        return {layout,vertices,indices,uniforms?layout.bytes-layout.uniforms:0u,samplers,images?image_slots:0u};
    }
    NativeDrawUpload()=default;
    NativeDrawUpload(dk::UniqueMemBlock memory,std::span<const std::byte> vertices,std::span<const std::byte> indices,bool with_uniforms=false)
        :layout_(Plan(vertices.size(),indices.size(),with_uniforms)),memory_(std::move(memory)),uniform_bytes_(with_uniforms?UniformBytes:0),has_samplers_(true),image_slots_(Slots){
        if(!memory_)throw std::bad_alloc();
        capacity_=memory_.getSize();
        if(capacity_<layout_.bytes)throw std::invalid_argument("short native draw upload block");
        cpu_=static_cast<std::byte*>(memory_.getCpuAddr());gpu_=memory_.getGpuAddr();
        if(!cpu_)throw std::invalid_argument("native upload memory is not CPU accessible");
        std::memcpy(cpu_,vertices.data(),vertices.size());
        if(!indices.empty())std::memcpy(cpu_+layout_.indices,indices.data(),indices.size());
        std::memset(cpu_+layout_.images,0,Slots*sizeof(DkImageDescriptor));
    }
    // Borrowed slice: the batch arena retains the SDK block until queue completion.
    NativeDrawUpload(std::byte* cpu,DkGpuAddr gpu,std::uint32_t bytes,std::span<const std::byte> vertices,
                     std::span<const std::byte> indices,bool with_uniforms=false,bool clear_images=true,bool with_samplers=true)
        :NativeDrawUpload(cpu,gpu,bytes,vertices,indices,PrepareArena(vertices.size(),indices.size(),with_uniforms,with_samplers),clear_images){}
    NativeDrawUpload(std::byte* cpu,DkGpuAddr gpu,std::uint32_t bytes,std::span<const std::byte> vertices,
                     std::span<const std::byte> indices,const ArenaPlan& plan,bool clear_images=true)
        :NativeDrawUpload(cpu,gpu,bytes,vertices.size(),indices,plan,clear_images,[vertices](std::byte* destination){
            if(!vertices.empty())std::memcpy(destination,vertices.data(),vertices.size());
        }){}
    template<class WriteVertices>
    NativeDrawUpload(std::byte* cpu,DkGpuAddr gpu,std::uint32_t bytes,std::size_t vertex_bytes,
                     std::span<const std::byte> indices,const ArenaPlan& plan,bool clear_images,WriteVertices&& write_vertices)
        :layout_(plan.layout_),capacity_(bytes),uniform_bytes_(plan.uniforms_),has_samplers_(plan.samplers_),image_slots_(plan.image_slots_),cpu_(cpu),gpu_(gpu){
        if(vertex_bytes!=plan.vertices_ || indices.size()!=plan.indices_)throw std::invalid_argument("native arena upload plan mismatch");
        if(!cpu_ || capacity_<layout_.bytes || gpu_%ArenaSliceAlignment)throw std::invalid_argument("invalid native arena upload slice");
        write_vertices(cpu_);
        if(!indices.empty())std::memcpy(cpu_+layout_.indices,indices.data(),indices.size());
        if(clear_images)ClearImages();
    }
    NativeDrawUpload(NativeDrawUpload&& other)noexcept
        :layout_(other.layout_),memory_(std::move(other.memory_)),capacity_(std::exchange(other.capacity_,0)),uniform_bytes_(std::exchange(other.uniform_bytes_,0)),has_samplers_(std::exchange(other.has_samplers_,false)),
         image_slots_(std::exchange(other.image_slots_,0)),cpu_(std::exchange(other.cpu_,nullptr)),gpu_(std::exchange(other.gpu_,0)){}
    NativeDrawUpload& operator=(NativeDrawUpload&& other){
        if(this!=&other){layout_=other.layout_;memory_=std::move(other.memory_);capacity_=std::exchange(other.capacity_,0);uniform_bytes_=std::exchange(other.uniform_bytes_,0);has_samplers_=std::exchange(other.has_samplers_,false);
            image_slots_=std::exchange(other.image_slots_,0);cpu_=std::exchange(other.cpu_,nullptr);gpu_=std::exchange(other.gpu_,0);}
        return *this;
    }
    NativeDrawUpload(const NativeDrawUpload&)=delete;
    NativeDrawUpload& operator=(const NativeDrawUpload&)=delete;
    void WriteImage(unsigned slot,const DkImageDescriptor& value){
        if(!image_slots_)throw std::logic_error("native upload has no image storage");
        if(slot>=image_slots_)throw std::out_of_range("native upload image slot");
        Write(layout_.images,slot,value);
    }
    void ClearImages(){if(!cpu_ || !image_slots_)throw std::logic_error("native upload has no image storage");std::memset(cpu_+layout_.images,0,image_slots_*sizeof(DkImageDescriptor));}
    void WriteSampler(unsigned slot,const DkSamplerDescriptor& value){if(!has_samplers_)throw std::logic_error("native upload has no sampler storage");Write(layout_.samplers,slot,value);}
    DkGpuAddr Vertices(){if(!layout_.indices)throw std::logic_error("native upload has no vertex storage");return Address(layout_.vertices);}
    DkGpuAddr Indices(){if(!layout_.indices)throw std::logic_error("native upload has no index storage");return Address(layout_.indices);}
    DkGpuAddr Images(){if(!image_slots_)throw std::logic_error("native upload has no image storage");return Address(layout_.images);}
    DkGpuAddr Samplers(){if(!has_samplers_)throw std::logic_error("native upload has no sampler storage");return Address(layout_.samplers);}
    std::span<std::byte> UniformStorage(){
        if(!cpu_ || !uniform_bytes_)throw std::logic_error("native draw has no uniform storage");
        return {cpu_+layout_.uniforms,uniform_bytes_};
    }
    DkGpuAddr UniformAddress(){
        if(!uniform_bytes_)throw std::logic_error("native draw has no uniform storage");
        return Address(layout_.uniforms);
    }
    std::uint32_t StorageBytes()const noexcept{return cpu_?capacity_:0;}
    dk::UniqueMemBlock TakeCompletedMemory()noexcept{capacity_=0;uniform_bytes_=0;has_samplers_=false;image_slots_=0;cpu_=nullptr;gpu_=0;return std::move(memory_);}
private:
    static_assert(UniformBytes%DK_UNIFORM_BUF_ALIGNMENT==0);
    static_assert((ArenaSliceAlignment&(ArenaSliceAlignment-1))==0);
    static_assert(ArenaSliceAlignment%alignof(float)==0 && ArenaSliceAlignment%alignof(std::uint32_t)==0);
    static_assert(DK_UNIFORM_BUF_ALIGNMENT%DK_IMAGE_DESCRIPTOR_ALIGNMENT==0);
    static_assert(DK_UNIFORM_BUF_ALIGNMENT%DK_SAMPLER_DESCRIPTOR_ALIGNMENT==0);
    static_assert(DK_MEMBLOCK_ALIGNMENT%DK_IMAGE_DESCRIPTOR_ALIGNMENT==0);
    static_assert(DK_MEMBLOCK_ALIGNMENT%DK_SAMPLER_DESCRIPTOR_ALIGNMENT==0);
    static_assert(sizeof(DkImageDescriptor)%DK_IMAGE_DESCRIPTOR_ALIGNMENT==0);
    static_assert(sizeof(DkSamplerDescriptor)%DK_SAMPLER_DESCRIPTOR_ALIGNMENT==0);
    Layout layout_{};
    dk::UniqueMemBlock memory_;
    std::uint32_t capacity_{};
    std::uint32_t uniform_bytes_{};
    bool has_samplers_{};
    unsigned image_slots_{};
    std::byte* cpu_{};DkGpuAddr gpu_{};
    template<class T>void Write(std::uint32_t offset,unsigned slot,const T& value){
        if(!cpu_ || slot>=Slots)throw std::out_of_range("native draw descriptor slot/lifetime");
        std::memcpy(cpu_+offset+slot*sizeof(T),&value,sizeof(value));
    }
    DkGpuAddr Address(std::uint32_t offset){
        if(!cpu_)throw std::logic_error("native draw upload lifetime ended");
        return gpu_+offset;
    }
};
}
