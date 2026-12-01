// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "material_combiner.hpp"
#include "fixed_vertex.hpp"
#include "fragment_uniforms.hpp"
#include <deko3d.h>
#include <algorithm>
#include <cstring>
#include <span>
namespace srhd_awa::matrixgame::materials::uniform_packet {
using Fragment=FragmentUniforms;
inline constexpr unsigned FogOffset=offsetof(Fragment,fog),RasterOffset=offsetof(Fragment,controls);
inline constexpr unsigned VertexOffset=(sizeof(Fragment)+DK_UNIFORM_BUF_ALIGNMENT-1)&~(DK_UNIFORM_BUF_ALIGNMENT-1);
inline constexpr unsigned Bytes=DK_MEMBLOCK_ALIGNMENT;
inline constexpr unsigned MinimumBytes=(VertexOffset+sizeof(VertexUniforms)+DK_UNIFORM_BUF_ALIGNMENT-1)&~(DK_UNIFORM_BUF_ALIGNMENT-1);
inline constexpr unsigned VertexBytes=MinimumBytes-VertexOffset;
static_assert(sizeof(Uniforms)<=FogOffset);
static_assert(FogOffset+sizeof(PixelFogUniforms)<=RasterOffset);
static_assert(RasterOffset+16<=VertexOffset && VertexOffset+sizeof(VertexUniforms)<=Bytes);
static_assert(VertexOffset%DK_UNIFORM_BUF_ALIGNMENT==0);
inline void WriteVertex(std::span<std::byte> output,const VertexUniforms& vertex){
    if(output.size()!=VertexBytes)throw std::length_error("material vertex uniform storage");
    std::memcpy(output.data(),&vertex,sizeof(vertex));
    std::memset(output.data()+sizeof(vertex),0,output.size()-sizeof(vertex));
}
inline void WriteFragmentFields(std::byte* output,const Uniforms& material,const PixelFogUniforms& fog,
                                const std::array<std::uint32_t,4>& controls){
    std::memset(output+RasterOffset+sizeof(controls),0,VertexOffset-RasterOffset-sizeof(controls));
    std::memcpy(output,&material,sizeof(material));
    std::memcpy(output+FogOffset,&fog,sizeof(fog));
    std::memcpy(output+RasterOffset,controls.data(),sizeof(controls));
}
inline void WriteFragment(std::span<std::byte> output,const Fragment& fragment){
    if(output.size()!=VertexOffset)throw std::length_error("material fragment uniform storage");
    std::memcpy(output.data(),&fragment,sizeof(fragment));
    std::memset(output.data()+sizeof(fragment),0,output.size()-sizeof(fragment));
}
inline void Write(std::span<std::byte> output,const Uniforms& material,const VertexUniforms* vertex,const PixelFogUniforms& fog,unsigned shade){
    if(output.size()!=MinimumBytes && output.size()<Bytes)throw std::length_error("material uniform packet storage");
    if(shade!=1 && shade!=2)throw std::invalid_argument("material uniform packet shading");
    // Write each byte once: preserve the fully-zeroed padding contract while
    // avoiding a whole-packet clear followed by overwriting all payloads.
    WriteFragmentFields(output.data(),material,fog,{shade,0,0,0});
    const auto bytes=std::min<std::size_t>(output.size(),Bytes);
    if(vertex)std::memset(output.data()+VertexOffset+sizeof(VertexUniforms),0,bytes-VertexOffset-sizeof(VertexUniforms));
    else std::memset(output.data()+VertexOffset,0,bytes-VertexOffset);
    if(vertex)std::memcpy(output.data()+VertexOffset,vertex,sizeof(*vertex));
}
}
