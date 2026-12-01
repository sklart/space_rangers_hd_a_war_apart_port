// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "pixel_fog.hpp"
#include <cstring>

namespace srhd_awa::matrixgame::materials {
// Match the single std140 Material block in material.frag.glsl.
struct alignas(16) FragmentUniforms {
    Uniforms material;
    PixelFogUniforms fog;
    std::array<std::uint32_t,4> controls;
    FragmentUniforms(const Uniforms& value,const PixelFogUniforms& fog_value,unsigned shade,bool alpha_target)noexcept
        :material(value),fog(fog_value),controls{shade,0,0,0}{AlphaTarget(material,alpha_target);}
    bool operator==(const FragmentUniforms& other)const noexcept{
        return std::memcmp(this,&other,sizeof(*this))==0;
    }
};
static_assert(sizeof(FragmentUniforms)==336 && offsetof(FragmentUniforms,fog)==272 &&
    offsetof(FragmentUniforms,controls)==320);
}
