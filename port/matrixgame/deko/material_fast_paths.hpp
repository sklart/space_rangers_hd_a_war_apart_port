// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "fixed_vertex.hpp"

namespace srhd_awa::matrixgame::materials {
// Extra bits in fields reserved by the native uniform ABI. The legacy
// cascade and the scalar oracle continue to use the low four bits only.
inline unsigned SelectSingleTextureStage(const Stage& stage)noexcept{
    if(stage.color[3]!=1 || !(stage.alpha[3]&1))
        return 0;
    const auto diffuse=[](unsigned arg){return arg==0 || arg==1;};
    const auto modulate=[&](unsigned a,unsigned b){
        return (a==2 && diffuse(b)) || (b==2 && diffuse(a));
    };
    unsigned rgb=0;
    if(stage.color[0]==4 && modulate(stage.color[1],stage.color[2]))rgb=16;
    if((stage.color[0]==2 && stage.color[1]==2) ||
       (stage.color[0]==3 && stage.color[2]==2))rgb=32;
    if(!rgb)return 0;
    unsigned alpha=0;
    if(stage.alpha[0]==2 || stage.alpha[0]==3){
        const auto arg=stage.alpha[stage.alpha[0]-1];
        if(arg==2)alpha=1;
        else if(arg==0)alpha=3; // DIFFUSE alpha, independent of opaque CURRENT.
        else if(arg!=1)return 0;
    }else if(stage.alpha[0]==4 && !(stage.alpha[3]&4) &&
             modulate(stage.alpha[1],stage.alpha[2]))alpha=2;
    else if(stage.alpha[0]!=1)return 0;
    return rgb|(alpha<<6);
}
inline unsigned SelectSingleTexturePath(const Uniforms& uniforms)noexcept{
    return uniforms.stages[1].color[0]==1?SelectSingleTextureStage(uniforms.stages[0]):0;
}

inline constexpr unsigned FactorRgb=256,FactorAlpha=512,SecondFactor=1024,LayeredAdd=2048,LayeredFactor=4096;
inline bool FactorCurrentStage(const Stage& stage)noexcept{
    return stage.color==std::array<std::uint32_t,4>{4,3,1,1} &&
        (stage.alpha[0]==1 || (stage.alpha[0]==2 && stage.alpha[1]==1)) &&
        !(stage.alpha[3]&7);
}
inline unsigned SelectExtendedTexturePath(const Uniforms& uniforms)noexcept{
    const auto& s=uniforms.stages;
    if(s[1].color[0]==1 && s[0].color[3]==1 && (s[0].alpha[3]&1)){
        const auto pair=[](unsigned a,unsigned b){return (a==2 && b==3) || (a==3 && b==2);};
        unsigned mode=0;
        if(s[0].color[0]==4 && pair(s[0].color[1],s[0].color[2]))mode=16|FactorRgb;
        if((s[0].color[0]==2 && s[0].color[1]==2) ||
           (s[0].color[0]==3 && s[0].color[2]==2))mode=32;
        if(mode && s[0].alpha[0]==4 && pair(s[0].alpha[1],s[0].alpha[2]))
            return mode|FactorAlpha|(2u<<6);
    }
    if(s[2].color[0]==1 && FactorCurrentStage(s[1])){
        if(const auto mode=SelectSingleTextureStage(s[0]))return mode|SecondFactor;
    }
    const bool factor=FactorCurrentStage(s[3]);
    const unsigned last=factor?4:3;
    if(s[last+1].color[0]!=1 ||
       s[0].color!=std::array<std::uint32_t,4>{2,2,2,1} ||
       s[0].alpha[0]!=2 || s[0].alpha[1]!=1 || (s[0].alpha[3]&7)!=1 ||
       s[1].color!=std::array<std::uint32_t,4>{4,2,1,5} ||
       s[1].alpha[0]!=2 || s[1].alpha[1]!=1 || (s[1].alpha[3]&7)!=1 ||
       s[2].color!=std::array<std::uint32_t,4>{4,2,0,1} ||
       s[2].alpha[0]!=2 || s[2].alpha[1]!=2 || (s[2].alpha[3]&7)!=1 ||
       s[last].color!=std::array<std::uint32_t,4>{7,5,1,1} ||
       s[last].alpha[0]!=2 || s[last].alpha[1]!=1 || (s[last].alpha[3]&7))
        return 0;
    return LayeredAdd|(factor?LayeredFactor:0);
}

inline unsigned NeededVertexWork(const Uniforms& material,const VertexUniforms& vertex)noexcept{
    unsigned word=256; // Zero is the original all-coordinates path.
    if(vertex.controls[0] && !(vertex.controls[3]&4))word|=512;
    for(unsigned i=0;i<8 && material.stages[i].color[0]!=1;++i){
        if(!(material.stages[i].alpha[3]&1))continue;
        word|=1u<<i;
        const auto mode=vertex.coordinates[i][0]&0xffff0000u;
        if(mode==0x10000u || mode==0x30000u)word|=512;
        if(mode==0x20000u || mode==0x30000u)word|=1024;
    }
    return word;
}
inline unsigned ActiveLightLimit(const VertexUniforms& vertex)noexcept{
    unsigned last=0;
    for(unsigned i=0;i<vertex.lights.size();++i)if(vertex.lights[i].direction[3]!=0)last=i+1;
    return last+1; // Zero denotes the original eight-light path.
}
}
