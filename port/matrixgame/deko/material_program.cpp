// SPDX-License-Identifier: GPL-2.0-or-later
#include "material_program.hpp"
#include <cstring>
#include <limits>
namespace srhd_awa::matrixgame::materials {
namespace {
std::uint32_t Size(std::size_t bytes){
    if(!bytes || bytes>std::numeric_limits<std::uint32_t>::max()-(DK_MEMBLOCK_ALIGNMENT-1))throw std::length_error("material allocation overflow");
    return (std::uint32_t(bytes)+DK_MEMBLOCK_ALIGNMENT-1)&~(DK_MEMBLOCK_ALIGNMENT-1);
}
}
DekoCombinerProgram::DekoCombinerProgram(dk::Device device,std::span<const std::byte> bytes,std::span<const std::byte> vertex):device_(device){
    if(!device)throw std::invalid_argument("material program requires a real device");
    if(bytes.size()<24)throw std::invalid_argument("short material DKSH");
    std::array<std::uint32_t,6> h;std::memcpy(h.data(),bytes.data(),24);
    if(h[0]!=0x48534b44 || h[1]<24 || h[1]>h[2] || !h[3] || std::uint64_t(h[2])+h[3]!=bytes.size() || h[4]<h[1] || h[4]>=h[2] || h[5]!=1)
        throw std::invalid_argument("invalid material DKSH extent");
    if(bytes.size()>std::numeric_limits<std::uint32_t>::max()-DK_SHADER_CODE_UNUSABLE_SIZE)throw std::length_error("material code overflow");
    code_=dk::MemBlockMaker{device,Size(bytes.size()+DK_SHADER_CODE_UNUSABLE_SIZE)}
        .setFlags(DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached|DkMemBlockFlags_Code).create();
    if(!code_)throw std::bad_alloc();
    std::memcpy(code_.getCpuAddr(),bytes.data(),bytes.size());
    dk::ShaderMaker{code_,0}.initialize(shader_);
    if(shader_.getStage()!=DkStage_Fragment)throw std::invalid_argument("material code is not fragment stage");
    if(!vertex.empty()){
        // Same extent validation as fragment; SDK initialization checks stage.
        if(vertex.size()<24)throw std::invalid_argument("short vertex DKSH");
        std::memcpy(h.data(),vertex.data(),24);
        if(h[0]!=0x48534b44 || h[1]<24 || h[1]>h[2] || !h[3] || std::uint64_t(h[2])+h[3]!=vertex.size() || h[4]<h[1] || h[4]>=h[2] || h[5]!=1)
            throw std::invalid_argument("invalid vertex DKSH extent");
        if(vertex.size()>std::numeric_limits<std::uint32_t>::max()-DK_SHADER_CODE_UNUSABLE_SIZE)throw std::length_error("vertex code overflow");
        vertex_code_=dk::MemBlockMaker{device,Size(vertex.size()+DK_SHADER_CODE_UNUSABLE_SIZE)}.setFlags(DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached|DkMemBlockFlags_Code).create();
        if(!vertex_code_)throw std::bad_alloc();std::memcpy(vertex_code_.getCpuAddr(),vertex.data(),vertex.size());
        dk::ShaderMaker{vertex_code_,0}.initialize(vertex_shader_);
        if(vertex_shader_.getStage()!=DkStage_Vertex)throw std::invalid_argument("material vertex code has wrong stage");
    }
}
bool DekoCombinerProgram::VertexReady()const noexcept{return vertex_code_ && dkShaderIsValid(&vertex_shader_) && dkShaderIsValid(&shader_);}
DekoCombinerProgram::Packet DekoCombinerProgram::Prepare(const Combiner& state,const std::array<DkResHandle,8>& textures,const VertexUniforms* vertex,bool alpha_target,const PixelFogUniforms* fog,std::uint32_t shade,dk::UniqueMemBlock completed_uniforms)const{
    if(shade!=1 && shade!=2)throw Incomplete("native material shading mode outside FLAT/GOURAUD");
    return PrepareUniforms(state.Prepare(),textures,vertex,alpha_target,fog,shade,std::move(completed_uniforms));
}
DekoCombinerProgram::Packet DekoCombinerProgram::PrepareUniforms(Uniforms value,const std::array<DkResHandle,8>& textures,const VertexUniforms* vertex,bool alpha_target,const PixelFogUniforms* fog,std::uint32_t shade,dk::UniqueMemBlock completed_uniforms)const{
    if(shade!=1 && shade!=2)throw Incomplete("native material shading mode outside FLAT/GOURAUD");
    AlphaTarget(value,alpha_target); // Validated per-draw value, before allocation or publication.
    if(vertex && !VertexReady())throw Incomplete("material vertex program unavailable");
    if(completed_uniforms && completed_uniforms.getSize()!=uniform_packet::Bytes)throw std::invalid_argument("material reusable uniform block extent");
    if(!completed_uniforms)completed_uniforms=dk::MemBlockMaker{device_,uniform_packet::Bytes}
        .setFlags(DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached).create();
    Packet out{std::move(completed_uniforms),vertex!=nullptr,textures};
    if(!out.uniforms)throw std::bad_alloc();
    const PixelFogUniforms disabled;
    uniform_packet::Write({static_cast<std::byte*>(out.uniforms.getCpuAddr()),uniform_packet::Bytes},value,vertex,fog?*fog:disabled,shade);
    return out;
}
DekoCombinerProgram::Binding DekoCombinerProgram::PrepareUniformSlice(
    const Uniforms& value,const std::array<DkResHandle,8>& textures,const VertexUniforms* vertex,bool alpha_target,
    const PixelFogUniforms* fog,std::uint32_t shade,std::span<std::byte> storage,DkGpuAddr address)const{
    const PixelFogUniforms disabled;
    return PrepareUniformSlice(uniform_packet::Fragment{value,fog?*fog:disabled,shade,alpha_target},
        textures,vertex,storage,address);
}
DekoCombinerProgram::Binding DekoCombinerProgram::PrepareUniformSlice(
    const uniform_packet::Fragment& fragment,const std::array<DkResHandle,8>& textures,
    const VertexUniforms* vertex,std::span<std::byte> storage,DkGpuAddr address)const{
    const auto shade=fragment.controls[0];
    if(shade!=1 && shade!=2)throw Incomplete("native material shading mode outside FLAT/GOURAUD");
    if(vertex && !VertexReady())throw Incomplete("material vertex program unavailable");
    if(address%DK_UNIFORM_BUF_ALIGNMENT)throw std::invalid_argument("material uniform slice alignment");
    uniform_packet::Write(storage,fragment.material,vertex,fragment.fog,shade);
    return {address,vertex!=nullptr,textures};
}
DekoCombinerProgram::Binding DekoCombinerProgram::PrepareVertexSlice(
    const std::array<DkResHandle,8>& textures,const VertexUniforms& vertex,
    std::span<std::byte> storage,DkGpuAddr address,DkGpuAddr fragment_address)const{
    if(!VertexReady())throw Incomplete("material vertex program unavailable");
    if(address%DK_UNIFORM_BUF_ALIGNMENT || fragment_address%DK_UNIFORM_BUF_ALIGNMENT)
        throw std::invalid_argument("material split uniform slice alignment");
    uniform_packet::WriteVertex(storage,vertex);
    return {address,true,textures,fragment_address};
}
void DekoCombinerProgram::Bind(dk::CmdBuf commands,const Packet& packet)const{
    if(!commands || !packet.uniforms)throw std::invalid_argument("material command/packet unavailable");
    Bind(commands,Binding{dkMemBlockGetGpuAddr(packet.uniforms),packet.has_vertex,packet.textures});
}
void DekoCombinerProgram::Bind(dk::CmdBuf commands,const Binding& packet,bool bind_fixed_state,
    bool bind_fragment_uniforms,bool bind_vertex_uniforms)const{
    if(!commands || packet.address==DK_GPU_ADDR_INVALID)throw std::invalid_argument("material command/packet unavailable");
    const auto fragment=packet.FragmentAddress();
    if(bind_fixed_state)commands.bindShaders(DkStageFlag_Fragment,{&shader_});
    if(packet.has_vertex){
        if(bind_fixed_state)commands.bindShaders(DkStageFlag_Vertex,{&vertex_shader_});
        if(bind_fixed_state || bind_vertex_uniforms)
            commands.bindUniformBuffer(DkStage_Vertex,0,packet.VertexAddress(),sizeof(VertexUniforms));
    }
    if(bind_fixed_state || bind_fragment_uniforms)
        commands.bindUniformBuffer(DkStage_Fragment,0,fragment,sizeof(uniform_packet::Fragment));
    if(bind_fixed_state)commands.bindTextures(DkStage_Fragment,0,packet.textures);
}
}
