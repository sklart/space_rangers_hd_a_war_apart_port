// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "fixed_vertex.hpp"
#include <cstring>

namespace srhd_awa::matrixgame::materials {
struct PackedVertex {
    Color position,normal,diffuse,specular;
    std::array<std::array<float,2>,8> uv;
};
static_assert(sizeof(PackedVertex)==128 && offsetof(PackedVertex,uv)==64);

inline bool CanPackVertex(std::uint32_t fvf)noexcept{
    const unsigned count=(fvf>>8)&15;
    if(count>8)return false;
    for(unsigned i=0;i<count;++i){
        const auto dimensions=(fvf>>(16+i*2))&3;
        if(dimensions==1 || dimensions==2)return false; // Three or four floats.
    }
    return true;
}

inline PackedVertex PackVertex(const Vertex& vertex)noexcept{
    PackedVertex result{vertex.position,vertex.normal,vertex.diffuse,vertex.specular,{}};
    for(unsigned i=0;i<8;++i)result.uv[i]={vertex.uv[i][0],vertex.uv[i][1]};
    return result;
}
inline constexpr unsigned PackedVertexBytes(unsigned uv_count)noexcept{return 64+8*uv_count;}

// A zero stride tag denotes the original 192-byte layout in cache entries.
// Packed tags are actual strides and travel with both GPU geometry caches.
struct VertexUpload {
    std::span<const Vertex> vertices;
    unsigned packed_stride{};
    bool fixed_uv_upload{};
    unsigned Stride()const noexcept{return packed_stride?packed_stride:sizeof(Vertex);}
    unsigned UvCount()const noexcept{return packed_stride?(packed_stride-64)/8:8;}
    std::size_t Bytes()const noexcept{return vertices.size()*Stride();}
    void Write(std::byte* destination)const noexcept{
        if(vertices.empty())return;
        if(!packed_stride){
            std::memcpy(destination,vertices.data(),vertices.size_bytes());
            return;
        }
        const auto uv_count=UvCount();
        static_assert(offsetof(Vertex,uv)==64);
        if(fixed_uv_upload){
            switch(uv_count){
            case 0:WriteFixed<0>(destination);return;
            case 1:WriteFixed<1>(destination);return;
            case 2:WriteFixed<2>(destination);return;
            case 3:WriteFixed<3>(destination);return;
            case 4:WriteFixed<4>(destination);return;
            case 8:WriteFixed<8>(destination);return;
            default:break;
            }
        }
        for(const auto& v:vertices){
            std::memcpy(destination,&v,offsetof(Vertex,uv));
            for(unsigned i=0;i<uv_count;++i)
                std::memcpy(destination+64+8*i,v.uv[i].data(),8);
            destination+=packed_stride;
        }
    }
private:
    template<unsigned Count>void WriteFixed(std::byte* destination)const noexcept{
        for(const auto& v:vertices){
            std::memcpy(destination,&v,offsetof(Vertex,uv));
            for(unsigned i=0;i<Count;++i)
                std::memcpy(destination+64+8*i,v.uv[i].data(),8);
            destination+=PackedVertexBytes(Count);
        }
    }
};
}
