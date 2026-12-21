// SPDX-License-Identifier: GPL-2.0-or-later
// Compare the exact compute GLSL to the pinned software rasterizer on Mesa/EGL.
#define GL_GLEXT_PROTOTYPES
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glcorearb.h>
#include "campaign_planet_packet.hpp"
#include "campaign_alpha_packet.hpp"
#include "campaign_sprite_packet.hpp"
#include "campaign_destination.hpp"
#include "pixels.hpp"
#include "okgf.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <type_traits>
#include <vector>
using namespace srhd_awa;
namespace {
GLuint Compile(const char* path) {
    std::ifstream file(path);assert(file);const std::string source{std::istreambuf_iterator<char>(file),{}};
    const char* text=source.c_str();auto shader=glCreateShader(GL_COMPUTE_SHADER);glShaderSource(shader,1,&text,nullptr);glCompileShader(shader);
    GLint ok=0;glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);if(!ok){char msg[4096];glGetShaderInfoLog(shader,sizeof(msg),nullptr,msg);std::puts(msg);}assert(ok);
    const auto program=glCreateProgram();glAttachShader(program,shader);glLinkProgram(program);glGetProgramiv(program,GL_LINK_STATUS,&ok);assert(ok);glDeleteShader(shader);return program;
}
template<class Packet> void Dispatch(GLuint program,const Packet& packet,std::span<const std::uint32_t> input,std::span<std::uint32_t> output,unsigned frame_pairs=0){
    GLuint buffers[2];glGenBuffers(2,buffers);glUseProgram(program);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER,buffers[0]);glBufferData(GL_SHADER_STORAGE_BUFFER,input.size_bytes(),input.data(),GL_STATIC_DRAW);glBindBufferBase(GL_SHADER_STORAGE_BUFFER,0,buffers[0]);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER,buffers[1]);glBufferData(GL_SHADER_STORAGE_BUFFER,output.size_bytes(),output.data(),GL_DYNAMIC_COPY);glBindBufferBase(GL_SHADER_STORAGE_BUFFER,1,buffers[1]);
    const bool row_owned=std::is_same_v<Packet,matrixgame::campaign_sprite::Packet> && (input[9]&0x80000000u);
    glDispatchCompute(row_owned?1:((frame_pairs?frame_pairs:packet.pairs)+7)/8,(packet.height+7)/8,1);glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT|GL_BUFFER_UPDATE_BARRIER_BIT);
    glGetBufferSubData(GL_SHADER_STORAGE_BUFFER,0,output.size_bytes(),output.data());assert(glGetError()==GL_NO_ERROR);glDeleteBuffers(2,buffers);
}
unsigned shared_cases=0;
template<class Packet,std::size_t N> void TestFrameDispatch(GLuint program,const Packet& packet,
    std::span<const std::uint32_t> input,const matrixgame::CampaignFrameLayout& layout,
    const std::array<std::uint16_t,N>& actual,const std::array<std::uint16_t,N>& expected){
    static_assert(N%2==0);
    std::vector<std::uint32_t> frame_input(input.begin(),input.end()),frame(N/2);
    std::memcpy(frame.data(),actual.data(),frame.size()*4);
    Packet::FrameOutput(frame_input,layout);
    Dispatch(program,packet,frame_input,frame,layout.Pairs());
    assert(std::memcmp(frame.data(),expected.data(),frame.size()*4)==0);
    std::vector<std::uint32_t> rollback(std::size_t(layout.Pairs())*layout.height);
    const int aligned_left=layout.left&~1,aligned_width=int(layout.Pairs())*2;
    matrixgame::campaign_destination::Read(rollback,actual.data(),layout.pitch,aligned_left,layout.top,aligned_width,layout.height);
    matrixgame::campaign_destination::Publish(rollback,frame.data(),layout.pitch,aligned_left,layout.top,aligned_width,layout.height);
    assert(std::memcmp(frame.data(),actual.data(),frame.size()*4)==0);
    ++shared_cases;
}
unsigned TestAlpha(GLuint program){
    using namespace platform::renderer_platform;
    constexpr int W=33,H=17,Pitch=40,S=29,SH=16,BgraPitch=124,IndexedPitch=32;
    std::array<std::uint8_t,BgraPitch*SH> bgra{};
    std::array<std::uint8_t,IndexedPitch*SH> indices{};
    std::array<std::uint8_t,256*4> palette{};
    for(unsigned i=0;i<256;++i){palette[i*4]=(i*73+17)&255;palette[i*4+1]=(i*23+31)&255;palette[i*4+2]=(i*131+3)&255;palette[i*4+3]=i;}
    for(int y=0;y<SH;++y)for(int x=0;x<S;++x){const unsigned n=unsigned(y*S+x);indices[y*IndexedPitch+x]=std::uint8_t(n);for(unsigned c=0;c<3;++c)bgra[y*BgraPitch+4*x+c]=std::uint8_t(n*17+c*31);bgra[y*BgraPitch+4*x+3]=std::uint8_t(n);}
    const auto* table=OKGF_MulTable256x256();
    unsigned cases=0;
    matrixgame::campaign_alpha::Packet packet;
    std::vector<std::uint32_t> input,output;
    for(auto mode:{CampaignAlphaMode::Bgra,CampaignAlphaMode::Indexed,CampaignAlphaMode::Atmosphere})
    for(int width:{1,3,17,28})for(int sourceOffset:{0,1}){
        std::array<std::uint16_t,Pitch*H> actual{},expected{};
        for(unsigned i=0;i<actual.size();++i)actual[i]=expected[i]=std::uint16_t(i*1237+123);
        CampaignAlphaRequest r;
        r.destination=actual.data();r.dest_width=W;r.dest_height=H;r.dest_pitch=Pitch*2;r.dest_x=3;r.dest_y=1;
        r.source=mode==CampaignAlphaMode::Bgra?bgra.data():indices.data();r.source_width=S;r.source_height=SH;
        r.source_pitch=mode==CampaignAlphaMode::Bgra?BgraPitch:IndexedPitch;r.source_x=sourceOffset;r.source_y=1;r.width=width;r.height=15;
        r.palette=mode==CampaignAlphaMode::Bgra?nullptr:palette.data();r.mode=mode;
        if(mode==CampaignAlphaMode::Bgra)OKGR_AlphaSimpleBuf_Draw_16(expected.data(),Pitch*2,3,1,bgra.data(),BgraPitch,sourceOffset,1,width,15);
        else if(mode==CampaignAlphaMode::Indexed)OKGR_AlphaSimpleBufPalAlpha_Draw_16(expected.data(),Pitch*2,3,1,indices.data(),IndexedPitch,sourceOffset,1,width,15,palette.data());
        else pas::blend_palette16(indices.data()+IndexedPitch+sourceOffset,expected.data()+Pitch+3,width,15,IndexedPitch-width,Pitch*2-width*2,palette.data(),table,true);
        assert(packet.Plan(r));
        input.assign(packet.input_words,0xffffffff);output.assign(packet.OutputWords(),0xffffffff);
        packet.Pack(r,input);packet.ReadDestination(r,output);
        TestFrameDispatch(program,packet,input,{r.dest_pitch,r.dest_x,r.dest_y,r.width,r.height},actual,expected);
        if(width&1)for(unsigned y=0;y<packet.height;++y)assert((output[y*packet.pairs+packet.pairs-1]>>16)==0);
        auto reference=output;const int refPitch=packet.pairs*4;
        if(mode==CampaignAlphaMode::Bgra)OKGR_AlphaSimpleBuf_Draw_16(reference.data(),refPitch,0,0,bgra.data(),BgraPitch,sourceOffset,1,width,15);
        else if(mode==CampaignAlphaMode::Indexed)OKGR_AlphaSimpleBufPalAlpha_Draw_16(reference.data(),refPitch,0,0,indices.data(),IndexedPitch,sourceOffset,1,width,15,palette.data());
        else pas::blend_palette16(indices.data()+IndexedPitch+sourceOffset,reference.data(),width,15,IndexedPitch-width,refPitch-width*2,palette.data(),table,true);
        Dispatch(program,packet,input,output);assert(output==reference);packet.Publish(r,output);
        assert(actual==expected);
        r.source=actual.data();r.source_width=W;r.source_height=H;r.source_pitch=Pitch*2;r.source_x=3;r.source_y=1;
        assert(!packet.Plan(r)); // Aliasing retains the original ordered CPU path.
        ++cases;
    }
    CampaignAlphaRequest threshold;threshold.mode=CampaignAlphaMode::Bgra;threshold.width=255;threshold.height=256;assert(!LargeCampaignAlpha(threshold));threshold.width=256;assert(LargeCampaignAlpha(threshold));
    return cases;
}
std::vector<std::uint8_t> SpriteData(platform::renderer_platform::CampaignSpriteMode mode,int w,int h){
    using Mode=platform::renderer_platform::CampaignSpriteMode;
    const bool alpha=mode==Mode::IndexedPremultiplied || mode==Mode::IndexedOpacityPremultiplied;
    const bool indexed=mode==Mode::IndexedWord || mode==Mode::IndexedOpacityWord || alpha;
    std::vector<std::uint8_t> data(16,0);
    auto word=[&](unsigned value,unsigned bytes){for(unsigned i=0;i<bytes;++i)data.push_back(std::uint8_t(value>>(i*8)));};
    auto put=[&](unsigned at,unsigned value){for(unsigned i=0;i<4;++i)data[at+i]=std::uint8_t(value>>(i*8));};
    put(4,w);put(8,h);
    if(indexed){data[12]=4;for(unsigned i=0;i<4;++i)word((i*12347u+17u)|(alpha?(i*19u)<<16:0u),alpha?4:2);}
    const auto start=data.size();
    for(int y=0;y<h;++y){
        if(y%7==0){data.push_back(128);continue;}
        data.push_back(3);data.push_back(std::uint8_t(128+w-6));
        for(int x=3;x<w-3;++x){
            if(mode==Mode::MaskWord)continue;
            if(mode==Mode::MaskAlpha)word((x*43+y*17)&255,1);
            else if(mode==Mode::ScaleWord)word((x+y*17)&63,1);
            else word(indexed?(x+y)%4:(x*729+y*329)&65535,indexed?1:2);
        }
        data.push_back(3);data.push_back(0);
    }
    put(0,unsigned(data.size()-start));return data;
}
void ReferenceSprite(const platform::renderer_platform::CampaignSpritePlane& p,void* pixels,int pitch,int left,int top){
    using Mode=platform::renderer_platform::CampaignSpriteMode;
    const OkgfRect clip{p.clip.left-left,p.clip.top-top,p.clip.right-1-left,p.clip.bottom-1-top};
    const auto* source=reinterpret_cast<const OkgfRleHeader*>(p.data.data());
    if(p.mode==Mode::PaletteAlpha || p.mode==Mode::RawWord || p.mode==Mode::PaletteWord || p.mode==Mode::BgraAlpha || p.mode==Mode::PixelAlpha || p.mode==Mode::SolidWord || p.mode==Mode::AlphaSolid64 || p.mode==Mode::AlphaSolid128 || p.mode==Mode::ShadowPixel){
        const int l=std::max(p.x,p.clip.left),t=std::max(p.y,p.clip.top),r=std::min(p.x+p.source_width,p.clip.right),b=std::min(p.y+p.source_height,p.clip.bottom);
        if(l>=r || t>=b)return;
        if(p.mode==Mode::PaletteAlpha)OKGR_AlphaSimpleBufPalAlpha_Draw_16(pixels,pitch,l-left,t-top,p.data.data(),p.source_pitch,l-p.x,t-p.y,r-l,b-t,p.palette.data());
        else if(p.mode==Mode::RawWord)OKGR_Copy_XY_XY_WORD(pixels,pitch,l-left,t-top,p.data.data(),p.source_pitch,l-p.x,t-p.y,r-l,b-t);
        else if(p.mode==Mode::PaletteWord)OKGR_PalCopy_XY_XY_WORD(pixels,pitch,l-left,t-top,p.data.data(),p.source_pitch,l-p.x,t-p.y,p.palette.data(),r-l,b-t);
        else if(p.mode==Mode::BgraAlpha)OKGR_AlphaSimpleBuf_Draw_16(pixels,pitch,l-left,t-top,p.data.data(),p.source_pitch,l-p.x,t-p.y,r-l,b-t);
        else if(p.mode==Mode::PixelAlpha || p.mode==Mode::ShadowPixel){
            auto* pixel=static_cast<std::uint8_t*>(pixels)+std::size_t(t-top)*pitch+std::size_t(l-left)*2;
            OKGR_PixelAlpha_16(pixel,p.color,p.alpha);
            if(p.mode==Mode::ShadowPixel){constexpr std::uint16_t masks[]{0xffff,0x7bef,0x39e7,0x18e3,0x0861,0x0020,0};
                const auto shift=std::min<unsigned>(p.shadow_shift,6);std::uint16_t value{};std::memcpy(&value,pixel,2);value=std::uint16_t((value>>shift)&masks[shift]);std::memcpy(pixel,&value,2);}
        }
        else if(p.mode==Mode::AlphaSolid64 || p.mode==Mode::AlphaSolid128){
            const OkgfRect bounds{l-left,t-top,r-left,b-top};
            auto draw=p.mode==Mode::AlphaSolid64?OKGR_Alpha64Trapezium_16:OKGR_Alpha128Trapezium_16;
            draw(pixels,pitch,l-left,r-left-1,t-top,l-left,r-left-1,b-top-1,p.color,&bounds);
        }else OKGR_Fill_WORD(static_cast<std::uint8_t*>(pixels)+std::size_t(t-top)*pitch+std::size_t(l-left)*2,pitch,r-l,b-t,p.color);
    }else if(p.mode==Mode::Word)OKGR_TransBuf_DrawClip_WORD(pixels,pitch,p.x-left,p.y-top,source,&clip);
    else if(p.mode==Mode::IndexedWord)OKGR_AlphaIndexed_CopyDrawClip_WORD(pixels,pitch,p.x-left,p.y-top,source,&clip);
    else if(p.mode==Mode::IndexedPremultiplied)OKGR_AlphaIndexed_AlphaDrawClip_16(pixels,pitch,p.x-left,p.y-top,source,&clip);
    else if(p.mode==Mode::IndexedOpacityWord)OKGR_AlphaIndexed_CopyDrawClip_Alpha_16(pixels,pitch,p.x-left,p.y-top,source,&clip,p.alpha);
    else if(p.mode==Mode::IndexedOpacityPremultiplied)OKGR_AlphaIndexed_AlphaDrawClip_Alpha_16(pixels,pitch,p.x-left,p.y-top,source,&clip,p.alpha);
    else if(p.mode==Mode::MaskWord)OKGR_MaskBuf_DrawClip_WORD(pixels,pitch,p.x-left,p.y-top,source,p.color,&clip);
    else if(p.mode==Mode::MaskAlpha)OKGR_TransBuf_FillAlphaClip_16(pixels,pitch,p.x-left,p.y-top,source,&clip,p.color);
    else if(p.mode==Mode::ScaleWord)OKGR_AlphaBuf_DrawClip_16(pixels,pitch,p.x-left,p.y-top,source,&clip);
    else if(p.mode==Mode::HalfWord)OKGR_TransBuf_HADrawClip_16(pixels,pitch,p.x-left,p.y-top,source,&clip);
    else if(p.mode==Mode::AddWord)OKGR_TransAlphaBuf_DrawClip_WORD(pixels,pitch,p.x-left,p.y-top,source,&clip);
}
unsigned TestSprites(GLuint program){
    using namespace platform::renderer_platform;
    constexpr int W=129,H=87,Pitch=136;
    matrixgame::campaign_sprite::Packet packet;
    std::vector<std::uint32_t> input,output;
    unsigned cases=0;
    for(int reverse=0;reverse<2;++reverse)for(int shift:{-12,0,9})for(int clipped=0;clipped<2;++clipped){
        std::array<std::uint16_t,Pitch*H> actual{},expected{};
        for(unsigned i=0;i<actual.size();++i)actual[i]=expected[i]=std::uint16_t(i*1237+123);
        auto word=SpriteData(CampaignSpriteMode::Word,73,53);
        auto indexed=SpriteData(CampaignSpriteMode::IndexedWord,65,57);
        auto premult=SpriteData(CampaignSpriteMode::IndexedPremultiplied,67,51);
        std::array<std::uint8_t,77*55> raw{};std::array<std::uint8_t,1024> palette{};
        for(unsigned i=0;i<raw.size();++i)raw[i]=std::uint8_t(i*17+13);
        for(unsigned i=0;i<256;++i){palette[4*i]=std::uint8_t(i*47);palette[4*i+1]=std::uint8_t(i*29);palette[4*i+2]=std::uint8_t(i*31);palette[4*i+3]=std::uint8_t(i);}
        ArcadePolygonClip clip=clipped?ArcadePolygonClip{9,7,111,76}:ArcadePolygonClip{0,0,W,H};
        std::array<CampaignSpritePlane,4> planes{{{CampaignSpriteMode::Word,5+shift,9,clip,word},
            {CampaignSpriteMode::IndexedWord,22,18+shift,clip,indexed},{CampaignSpriteMode::IndexedPremultiplied,45+shift,25,clip,premult},
            {CampaignSpriteMode::PaletteAlpha,19+shift,31,clip,raw,73,55,77,palette}}};
        if(reverse)std::reverse(planes.begin(),planes.end());
        CampaignSpriteBatchRequest request{actual.data(),W,H,Pitch*2,planes,ReferenceSprite};
        for(const auto& plane:planes)ReferenceSprite(plane,expected.data(),Pitch*2,0,0);
        assert(packet.Plan(request));input.assign(packet.input_words,0xffffffff);assert(packet.Pack(request,input));
        TestFrameDispatch(program,packet,input,{request.pitch,packet.left,packet.top,packet.width,packet.height},actual,expected);
        output.assign(packet.OutputWords(),0xffffffff);packet.ReadDestination(request,output);
        auto reference=output;
        for(const auto& plane:planes)ReferenceSprite(plane,reference.data(),packet.pairs*4,packet.left,packet.top);
        Dispatch(program,packet,input,output);assert(output==reference);packet.Publish(request,output);assert(actual==expected);
        // A truncated RLE stream must be rejected before the original frame changes.
        auto& malformed=*std::find_if(planes.begin(),planes.end(),[](const auto& plane){return plane.mode==CampaignSpriteMode::Word;});
        malformed.data=malformed.data.first(malformed.data.size()-1);
        assert(packet.Plan(request));input.assign(packet.input_words,0);assert(!packet.Pack(request,input));assert(actual==expected);
        ++cases;
    }
    return cases;
}
unsigned TestUi(GLuint program){
    using namespace platform::renderer_platform;
    using Mode=CampaignSpriteMode;
    constexpr int W=128,H=88,Pitch=136;
    unsigned cases=0;
    for(int variant=0;variant<6;++variant){
        alignas(4) std::array<std::uint16_t,Pitch*H> actual{},expected{};
        for(unsigned i=0;i<actual.size();++i)actual[i]=expected[i]=std::uint16_t(i*1237+123);
        const auto mask=SpriteData(Mode::MaskWord,13,17),alpha=SpriteData(Mode::MaskAlpha,15,19);
        const auto scale=SpriteData(Mode::ScaleWord,63,51),add=SpriteData(Mode::AddWord,63,51),half=SpriteData(Mode::HalfWord,57,38);
        const auto opacity_word=SpriteData(Mode::IndexedOpacityWord,53,33),opacity_alpha=SpriteData(Mode::IndexedOpacityPremultiplied,45,33);
        std::array<std::uint8_t,64*37*4> raw{};std::array<std::uint8_t,512> palette{};
        for(unsigned i=0;i<raw.size();++i)raw[i]=std::uint8_t(i*47+17);
        for(unsigned i=0;i<palette.size();++i)palette[i]=std::uint8_t(i*31+29);
        const ArcadePolygonClip clip=variant%2?ArcadePolygonClip{9,7,111,76}:ArcadePolygonClip{0,0,W,H};
        std::vector<CampaignSpritePlane> planes;
        if(variant<2){
            for(int i=0;i<45;++i){
                const int x=3+(i%15)*7,y=7+(i/15)*19;
                planes.push_back({Mode::MaskWord,x,y,clip,mask,0,0,0,{},std::uint16_t(i*1237)});
                planes.push_back({Mode::MaskAlpha,x+1,y+1,clip,alpha,0,0,0,{},std::uint16_t(i*731+31)});
            }
        }else if(variant<4){
            for(int i=0;i<180;++i)planes.push_back({Mode::PixelAlpha,21+(i*17)%47,19+(i*23)%40,clip,{},1,1,0,{},std::uint16_t(i*2137),std::uint8_t(i*37)});
            planes.push_back({Mode::SolidWord,27,23,clip,{},53,1,0,{},0xffff});
            planes.push_back({Mode::SolidWord,34,11,clip,{},1,49,0,{},0x07ef});
            planes.push_back({Mode::AlphaSolid64,17,14,clip,{},61,43,0,{},0xffff});
            planes.push_back({Mode::AlphaSolid128,28,21,clip,{},51,26,0,{},0x1234});
        }else{
            planes={{Mode::RawWord,7,5,clip,raw,61,36,128},
                {Mode::PaletteWord,21,17,clip,raw,57,33,64,palette},
                {Mode::BgraAlpha,43,27,clip,raw,61,36,256},
                {Mode::ScaleWord,19+variant%2,15,clip,scale},
                {Mode::AddWord,19+variant%2,15,clip,add},
                {Mode::HalfWord,25,11,clip,half},
                {Mode::IndexedOpacityWord,35,23,clip,opacity_word,0,0,0,{},0,123},
                {Mode::IndexedOpacityPremultiplied,41,31,clip,opacity_alpha,0,0,0,{},0,248}};
        }
        if(variant%2)std::reverse(planes.begin(),planes.end());
        CampaignSpriteBatchRequest request{actual.data(),W,H,Pitch*2,planes,ReferenceSprite,true};
        for(const auto& plane:planes)ReferenceSprite(plane,expected.data(),Pitch*2,0,0);
        matrixgame::campaign_sprite::Packet packet;assert(packet.Plan(request));
        std::vector<std::uint32_t> input(packet.input_words,0xffffffff);assert(packet.Pack(request,input));
        TestFrameDispatch(program,packet,input,{request.pitch,packet.left,packet.top,packet.width,packet.height},actual,expected);
        std::vector<std::uint32_t> output(packet.OutputWords());packet.ReadDestination(request,output);
        Dispatch(program,packet,input,output);packet.Publish(request,output);assert(actual==expected);
        ++cases;
    }
    // Two pixels at an odd address form an unaligned DWORD in OKGF. The row
    // dispatch preserves the exact carry into the next aligned word.
    alignas(4) std::array<std::uint16_t,Pitch*H> frame{},expected{};
    for(unsigned i=0;i<frame.size();++i)frame[i]=expected[i]=std::uint16_t(0xff00u+i*271u);
    auto add=SpriteData(Mode::AddWord,8,7);
    std::array<CampaignSpritePlane,2> unsafe{{{Mode::SolidWord,0,0,{0,0,W,H},{},32,32,0,{},0xfff0},
        {Mode::AddWord,0,0,{0,0,W,H},add}}};
    CampaignSpriteBatchRequest request{frame.data(),W,H,Pitch*2,unsafe,ReferenceSprite,true};
    matrixgame::campaign_sprite::Packet packet;assert(packet.Plan(request));std::vector<std::uint32_t> input(packet.input_words);
    for(const auto& plane:unsafe)ReferenceSprite(plane,expected.data(),Pitch*2,0,0);
    assert(packet.Pack(request,input) && (input[9]&0x80000000u));
    TestFrameDispatch(program,packet,input,{request.pitch,packet.left,packet.top,packet.width,packet.height},frame,expected);
    std::vector<std::uint32_t> output(packet.OutputWords());packet.ReadDestination(request,output);
    Dispatch(program,packet,input,output);packet.Publish(request,output);assert(frame==expected);
    return cases+1;
}
void TestUiLines(GLuint program){
    using namespace platform::renderer_platform;
    constexpr int W=128,H=88,Pitch=136;
    alignas(4) std::array<std::uint16_t,Pitch*H> actual{},expected{};
    for(unsigned i=0;i<actual.size();++i)actual[i]=expected[i]=std::uint16_t(i*1237+71);
    const OkgfRect clip{9,7,111,76};
    const std::array<std::array<int,4>,5> lines{{{-6,12,53,35},{55,17,21,62},{40,61,72,29},{32,31,32,31},{69,24,32,24}}};
    std::vector<CampaignSpritePlane> planes;
    for(unsigned i=0;i<lines.size();++i){
        auto [x,y,x2,y2]=lines[i];const auto color=std::uint16_t(0x71a1+i*1239);const auto alpha=std::uint8_t(i*57);
        OKGR_Line_DrawClip_Alpha_16(expected.data(),Pitch*2,x,y,x2,y2,color,alpha,&clip);
        if(!OKGR_Line_Clip(&x,&y,&x2,&y2,&clip))continue;
        std::array<CampaignSpritePlane,256> commands{};
        const auto count=CampaignLinePlanes(commands,x,y,x2,y2,color,true,alpha);assert(count);
        planes.insert(planes.end(),commands.begin(),commands.begin()+count);
    }
    CampaignSpriteBatchRequest request{actual.data(),W,H,Pitch*2,planes,ReferenceSprite,true};
    matrixgame::campaign_sprite::Packet packet;assert(packet.Plan(request));
    std::vector<std::uint32_t> input(packet.input_words);assert(packet.Pack(request,input));
    TestFrameDispatch(program,packet,input,{request.pitch,packet.left,packet.top,packet.width,packet.height},actual,expected);
    std::puts("PASS clipped alpha lines with opaque first pixel and original Bresenham tie rule");
}
void TestAnimatedLines(GLuint program){
    using namespace platform::renderer_platform;
    constexpr int W=128,H=88,Pitch=136;
    alignas(4) std::array<std::uint16_t,Pitch*H> actual{},expected{};
    std::array<std::uint8_t,W*H> shadow{};
    for(unsigned i=0;i<actual.size();++i)actual[i]=expected[i]=std::uint16_t(i*1237+71);
    for(unsigned i=0;i<shadow.size();++i)shadow[i]=i%8;
    const OkgfRect clip{9,7,111,76};std::vector<CampaignSpritePlane> planes;
    const std::array<std::array<int,4>,3> lines{{{3,15,67,30},{61,11,29,60},{29,60,78,35}}};
    for(unsigned i=0;i<lines.size();++i){
        auto [x,y,x2,y2]=lines[i];const int phase=340-i*47;const std::uint16_t color=std::uint16_t(0x71a1+i*1239);
        if(i)OKGR_AnimShadowLine_Draw_16(expected.data(),Pitch*2,x,y,x2,y2,color,phase,&clip,shadow.data(),W);
        else OKGR_AnimLine_Draw_16(expected.data(),Pitch*2,x,y,x2,y2,color,phase,&clip);
        std::array<CampaignSpritePlane,256> commands{};
        const auto count=CampaignLinePlanes(commands,x,y,x2,y2,color,true,0,phase);assert(count);
        for(std::size_t j=0;j<count;++j){auto p=commands[j];if(p.x<clip.left || p.x>=clip.right || p.y<clip.top || p.y>=clip.bottom)continue;
            if(i){p.mode=CampaignSpriteMode::ShadowPixel;p.shadow_shift=shadow[p.y*W+p.x];}planes.push_back(p);}
    }
    CampaignSpriteBatchRequest request{actual.data(),W,H,Pitch*2,planes,ReferenceSprite,true};
    matrixgame::campaign_sprite::Packet packet;assert(packet.Plan(request));std::vector<std::uint32_t> input(packet.input_words);assert(packet.Pack(request,input));
    TestFrameDispatch(program,packet,input,{request.pitch,packet.left,packet.top,packet.width,packet.height},actual,expected);
    std::puts("PASS animated and shadowed lines with original phase table and RGB565 masks");
}
void TestSpriteScope(){
    using namespace platform::renderer_platform;
    struct Presenter : Rgb565Presenter {
        unsigned batches{},planes{};
        bool sprites=true,ui=false;
        PresentationDiagnostics Present(const void*,int,int,int)override{return {};}
        bool CampaignSpritesEnabled()const noexcept override{return sprites;}
        bool CampaignUiEnabled()const noexcept override{return ui;}
        bool DrawCampaignSprites(const CampaignSpriteBatchRequest& request)override{++batches;planes+=request.planes.size();return false;}
    } presenter;
    Rgb565PresentationScope registration(presenter);
    std::array<std::uint16_t,8> destination{};int owner=0;
    {
    CampaignSpriteScope scope(&owner,destination.data(),8,1,16,true);
    assert(!CampaignSpriteScope::QueueFor(&owner));
    const auto previous=scope.BeginControl(true);
    assert(CampaignSpriteScope::QueueFor(&owner)==&scope);
    std::array<std::uint8_t,16> bytes{};bytes[0]=23;
    CampaignSpritePlane plane{CampaignSpriteMode::Word,0,0,{0,0,8,1},bytes};
    auto draw=[](const CampaignSpritePlane& p,void* pixels,int,int,int){auto* out=static_cast<std::uint16_t*>(pixels);out[0]=out[0]*2+p.data[0];};
    assert(scope.Queue(std::span(&plane,1),draw));bytes[0]=7;
    assert(scope.Queue(std::span(&plane,1),draw));bytes[0]=99;
    scope.EndControl(true,previous);
    assert(!CampaignSpriteScope::QueueFor(&owner) && destination[0]==0);
    const auto old=scope.BeginControl(false); // An incompatible control sees the completed frame.
    assert(destination[0]==53 && presenter.batches==1 && presenter.planes==2);
    scope.EndControl(false,old);
    CampaignSpriteScope::InvalidateFor(&owner);
    assert(!CampaignSpriteScope::For(&owner));
    }
    presenter.sprites=false;presenter.ui=true;
    CampaignSpriteScope scope(&owner,destination.data(),8,1,16,true,false);
    assert(CampaignSpriteScope::UiFor(&owner,destination.data(),16)==&scope);
    assert(!CampaignSpriteScope::UiFor(&owner,destination.data(),20));
    const auto previous=scope.BeginControl(true);
    assert(!CampaignSpriteScope::ShipFor(&owner));
    std::array<std::uint8_t,2> image{17,0};std::array<std::uint8_t,2> palette{29,0};
    CampaignSpritePlane plane{CampaignSpriteMode::PaletteWord,0,0,{0,0,8,1},image,1,1,1,palette};
    auto draw=[](const CampaignSpritePlane& p,void* pixels,int,int,int){static_cast<std::uint16_t*>(pixels)[1]=p.data[0]*2+p.palette[0];};
    assert(scope.Queue(std::span(&plane,1),draw));image[0]=0;palette[0]=0;
    scope.EndControl(true,previous);scope.Flush();
    assert(destination[1]==63 && presenter.batches==2 && presenter.planes==3);
}
void TestFrameChain(GLuint planet_program,GLuint alpha_program,GLuint sprite_program,
                    const OkgfPlanetTemplate& geometry,const OkgfLightBuffer& light,
                    const std::uint8_t* texture,const std::uint16_t* palette){
    using namespace platform::renderer_platform;
    constexpr int W=128,H=88,Pitch=132;
    std::array<std::uint16_t,Pitch*H> actual{},expected{};
    for(unsigned i=0;i<actual.size();++i)actual[i]=expected[i]=std::uint16_t(i*1237+71);
    GLuint buffers[2];glGenBuffers(2,buffers);glBindBuffer(GL_SHADER_STORAGE_BUFFER,buffers[1]);
    glBufferData(GL_SHADER_STORAGE_BUFFER,sizeof(actual),actual.data(),GL_DYNAMIC_COPY);glBindBufferBase(GL_SHADER_STORAGE_BUFFER,1,buffers[1]);
    auto compute=[&](GLuint program,std::span<const std::uint32_t> input,const matrixgame::CampaignFrameLayout& layout){
        glUseProgram(program);glBindBuffer(GL_SHADER_STORAGE_BUFFER,buffers[0]);
        glBufferData(GL_SHADER_STORAGE_BUFFER,input.size_bytes(),input.data(),GL_STATIC_DRAW);glBindBufferBase(GL_SHADER_STORAGE_BUFFER,0,buffers[0]);
        glDispatchCompute((layout.Pairs()+7)/8,(layout.height+7)/8,1);glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT|GL_BUFFER_UPDATE_BARRIER_BIT);
    };
    CampaignPlanetRequest planet;planet.pixels=actual.data();planet.width=W;planet.height=H;planet.pitch=Pitch*2;
    planet.left=0;planet.top=0;planet.right=W;planet.bottom=H;planet.center_x=50;planet.center_y=40;
    planet.geometry=&geometry;planet.light=&light;planet.width_mask=7;planet.layer_count=1;
    planet.layers[0]={texture,8,5,20,1,-2,palette,2};
    const OkgfRect clip{0,0,W,H};
    OKGR_Planet2_DrawAndLightClip_16(expected.data(),Pitch*2,&geometry,texture,20,7,-2,&light,palette,50,40,&clip);
    matrixgame::campaign_planet::Packet p;assert(p.Plan(planet));std::vector<std::uint32_t> input(p.input_words);assert(p.Pack(planet,input));
    matrixgame::CampaignFrameLayout layout{Pitch*2,p.left,p.top,p.width,p.height};p.FrameOutput(input,layout);compute(planet_program,input,layout);

    std::array<std::uint8_t,40*32*4> rgba{};for(unsigned i=0;i<rgba.size();++i)rgba[i]=std::uint8_t(i*43+17);
    CampaignAlphaRequest a;a.destination=actual.data();a.dest_width=W;a.dest_height=H;a.dest_pitch=Pitch*2;a.dest_x=31;a.dest_y=23;
    a.source=rgba.data();a.source_width=40;a.source_height=32;a.source_pitch=40*4;a.width=37;a.height=31;a.mode=CampaignAlphaMode::Bgra;
    matrixgame::campaign_alpha::Packet alpha;
    auto blend=[&]{
        OKGR_AlphaSimpleBuf_Draw_16(expected.data(),Pitch*2,a.dest_x,a.dest_y,rgba.data(),a.source_pitch,0,0,a.width,a.height);
        assert(alpha.Plan(a));input.resize(alpha.input_words);alpha.Pack(a,input);
        layout={Pitch*2,a.dest_x,a.dest_y,a.width,a.height};alpha.FrameOutput(input,layout);compute(alpha_program,input,layout);
    };
    blend();
    auto opaque=SpriteData(CampaignSpriteMode::IndexedWord,65,57),transparent=SpriteData(CampaignSpriteMode::IndexedPremultiplied,67,51);
    std::array<CampaignSpritePlane,2> planes{{{CampaignSpriteMode::IndexedWord,25,11,{0,0,W,H},opaque},
        {CampaignSpriteMode::IndexedPremultiplied,41,20,{0,0,W,H},transparent}}};
    CampaignSpriteBatchRequest sprite{actual.data(),W,H,Pitch*2,planes,ReferenceSprite};
    for(const auto& plane:planes)ReferenceSprite(plane,expected.data(),Pitch*2,0,0);
    matrixgame::campaign_sprite::Packet s;assert(s.Plan(sprite));input.resize(s.input_words);assert(s.Pack(sprite,input));
    layout={Pitch*2,s.left,s.top,s.width,s.height};s.FrameOutput(input,layout);compute(sprite_program,input,layout);
    a.dest_x=49;a.dest_y=35;blend();
    glBindBuffer(GL_SHADER_STORAGE_BUFFER,buffers[1]);glGetBufferSubData(GL_SHADER_STORAGE_BUFFER,0,sizeof(actual),actual.data());
    assert(glGetError()==GL_NO_ERROR && actual==expected);glDeleteBuffers(2,buffers);
}
}
int main(int argc,char** argv){
    assert(argc==4);auto platformDisplay=reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));assert(platformDisplay);
    const auto display=platformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);EGLint major,minor;assert(eglInitialize(display,&major,&minor));assert(eglBindAPI(EGL_OPENGL_API));
    const EGLint attrs[]{EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_BIT,EGL_NONE};EGLConfig cfg;EGLint count;assert(eglChooseConfig(display,attrs,&cfg,1,&count)&&count);
    const EGLint ctxattrs[]{EGL_CONTEXT_MAJOR_VERSION,4,EGL_CONTEXT_MINOR_VERSION,5,EGL_CONTEXT_OPENGL_PROFILE_MASK,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,EGL_NONE};
    const auto context=eglCreateContext(display,cfg,EGL_NO_CONTEXT,ctxattrs);assert(context!=EGL_NO_CONTEXT);assert(eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,context));
    std::printf("GL_RENDERER=%s\n",glGetString(GL_RENDERER));const auto program=Compile(argv[1]);
    constexpr int W=19,H=15,Pitch=24,TexW=8,TexH=5,TexPitch=20;
    std::array<OkgfPlanetScanline,5> rows{};std::array<std::array<OkgfPlanetSample,7>,5> samples{};
    for(int y=0;y<5;++y){const int inset=y==0||y==4?1:0;const int n=7-2*inset;rows[y]={y,-3+inset,n,1,n-2,1,samples[y].data()};for(int x=0;x<n;++x)samples[y][x]={std::uint16_t(x+y),std::uint16_t((x*17+y*9)%64)};}
    OkgfPlanetTemplate geometry{7,5,-3,-2,rows.data()};std::array<std::uint8_t,16*16> light_pixels{};
    for(unsigned i=0;i<light_pixels.size();++i)light_pixels[i]=std::uint8_t(i*29+7);
    OkgfLightBuffer light{16,16,16,8,8,light_pixels.data()};
    std::array<std::array<std::uint8_t,TexPitch*TexH>,4> texture{};
    std::array<std::array<std::uint16_t,256*64>,4> palette{};
    for(unsigned layer=0;layer<4;++layer){for(unsigned i=0;i<texture[layer].size();++i)texture[layer][i]=std::uint8_t(i*17+layer*71);for(unsigned i=0;i<palette[layer].size();++i)palette[layer][i]=std::uint16_t(i*939+layer*829);}
    unsigned cases=0;
    matrixgame::campaign_planet::Packet packet;
    std::vector<std::uint32_t> input,output;
    for(unsigned variant:{2u,3u})for(unsigned layers:{1u,2u,4u})for(const OkgfRect clip:{OkgfRect{0,0,W,H},OkgfRect{6,5,11,9},OkgfRect{8,6,9,10},OkgfRect{15,0,W,H}}){
        std::array<std::uint16_t,Pitch*H> actual{},expected{};for(unsigned i=0;i<actual.size();++i)actual[i]=expected[i]=std::uint16_t(i*237+1337);
        platform::renderer_platform::CampaignPlanetRequest request;
        request.pixels=actual.data();request.width=W;request.height=H;request.pitch=Pitch*2;request.left=clip.left;request.top=clip.top;request.right=clip.right;request.bottom=clip.bottom;
        request.center_x=8;request.center_y=7;request.geometry=&geometry;request.light=&light;request.width_mask=7;request.layer_count=layers;
        for(unsigned i=0;i<layers;++i){const auto kind=i?4:variant;const int offset=int(i)*3-4;request.layers[i]={texture[i].data(),TexW,TexH,TexPitch,kind==2?1:2,offset,palette[i].data(),kind};
            auto draw=kind==2?OKGR_Planet2_DrawAndLightClip_16:kind==3?OKGR_Planet3_DrawAndLightClip_16:OKGR_Planet4_DrawAndLightClip_16;
            draw(expected.data(),Pitch*2,&geometry,texture[i].data(),TexPitch,7,offset,&light,palette[i].data(),8,7,&clip);
        }
        assert(packet.Plan(request));
        if(packet.OutputWords()){
            input.assign(packet.input_words,0xffffffff);assert(packet.Pack(request,input));
            TestFrameDispatch(program,packet,input,{request.pitch,packet.left,packet.top,packet.width,packet.height},actual,expected);
            output.assign(packet.OutputWords(),0xffffffff);
            packet.ReadDestination(request,output);
            if(packet.width&1)for(int y=0;y<packet.height;++y)assert((output[y*packet.pairs+packet.pairs-1]>>16)==0);
            auto reference=output;const OkgfRect cropped{0,0,packet.width,packet.height};
            for(unsigned i=0;i<layers;++i){const auto& layer=request.layers[i];
                auto draw=layer.variant==2?OKGR_Planet2_DrawAndLightClip_16:layer.variant==3?OKGR_Planet3_DrawAndLightClip_16:OKGR_Planet4_DrawAndLightClip_16;
                draw(reference.data(),packet.pairs*4,&geometry,texture[i].data(),TexPitch,7,layer.map_offset,&light,palette[i].data(),8-packet.left,7-packet.top,&cropped);
            }
            Dispatch(program,packet,input,output);assert(output==reference);packet.Publish(request,output);
        }
        if(actual!=expected){for(unsigned i=0;i<actual.size();++i)if(actual[i]!=expected[i]){std::fprintf(stderr,"mismatch case=%u pixel=%u actual=%04x expected=%04x\n",cases,i,actual[i],expected[i]);break;}return 1;}++cases;
    }
    const auto alphaProgram=Compile(argv[2]);const auto alphaCases=TestAlpha(alphaProgram);
    std::printf("PASS %u full framebuffer equality alpha cases: BGRA, indexed, atmosphere, pitch, clipping and alias fallback\n",alphaCases);
    const auto spriteProgram=Compile(argv[3]);const auto spriteCases=TestSprites(spriteProgram);
    const auto uiCases=TestUi(spriteProgram);std::printf("PASS %u UI batches: glyph masks, particles, solids, raw images and aligned/unaligned alpha word carries\n",uiCases);
    TestUiLines(spriteProgram);
    TestAnimatedLines(spriteProgram);
    std::printf("PASS %u full framebuffer equality sprite cases: ordered overlap, clipping, RLE word and indexed planes, malformed input fallback\n",spriteCases);
    TestSpriteScope();std::puts("PASS sprite scope ownership, ordered CPU replay and control boundary");
    std::printf("PASS %u direct full-frame RGB565 cases, including preserved neighbouring half-words, padding and rollback\n",shared_cases);
    TestFrameChain(program,alphaProgram,spriteProgram,geometry,light,texture[0].data(),palette[0].data());
    std::puts("PASS ordered planet, alpha, sprite and alpha passes on a single resident framebuffer");
    glDeleteProgram(program);glDeleteProgram(alphaProgram);glDeleteProgram(spriteProgram);
    eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);eglDestroyContext(display,context);eglTerminate(display);
    std::printf("PASS %u full framebuffer equality cases: all three OKGF variants, clouds, clipping, pitch and odd widths\n",cases);
}
