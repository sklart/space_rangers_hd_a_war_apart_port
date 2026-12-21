// SPDX-License-Identifier: GPL-2.0-or-later
// Compare the exact compute GLSL to the pinned software rasterizer on Mesa/EGL.
#define GL_GLEXT_PROTOTYPES
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glcorearb.h>
#include "campaign_planet_packet.hpp"
#include "okgf.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
using namespace srhd_awa;
namespace {
GLuint Compile(const char* path) {
    std::ifstream file(path);assert(file);const std::string source{std::istreambuf_iterator<char>(file),{}};
    const char* text=source.c_str();auto shader=glCreateShader(GL_COMPUTE_SHADER);glShaderSource(shader,1,&text,nullptr);glCompileShader(shader);
    GLint ok=0;glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);if(!ok){char msg[4096];glGetShaderInfoLog(shader,sizeof(msg),nullptr,msg);std::puts(msg);}assert(ok);
    const auto program=glCreateProgram();glAttachShader(program,shader);glLinkProgram(program);glGetProgramiv(program,GL_LINK_STATUS,&ok);assert(ok);glDeleteShader(shader);return program;
}
void Dispatch(GLuint program,matrixgame::campaign_planet::Packet& packet){
    GLuint buffers[2];glGenBuffers(2,buffers);glUseProgram(program);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER,buffers[0]);glBufferData(GL_SHADER_STORAGE_BUFFER,packet.input.size()*4,packet.input.data(),GL_STATIC_DRAW);glBindBufferBase(GL_SHADER_STORAGE_BUFFER,0,buffers[0]);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER,buffers[1]);glBufferData(GL_SHADER_STORAGE_BUFFER,packet.output.size()*4,packet.output.data(),GL_DYNAMIC_COPY);glBindBufferBase(GL_SHADER_STORAGE_BUFFER,1,buffers[1]);
    glDispatchCompute((packet.pairs+7)/8,(packet.height+7)/8,1);glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT|GL_BUFFER_UPDATE_BARRIER_BIT);
    glGetBufferSubData(GL_SHADER_STORAGE_BUFFER,0,packet.output.size()*4,packet.output.data());assert(glGetError()==GL_NO_ERROR);glDeleteBuffers(2,buffers);
}
}
int main(int argc,char** argv){
    assert(argc==2);auto platformDisplay=reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));assert(platformDisplay);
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
    for(unsigned variant:{2u,3u})for(unsigned layers:{1u,2u,4u})for(const OkgfRect clip:{OkgfRect{0,0,W,H},OkgfRect{6,5,11,9},OkgfRect{8,6,9,10},OkgfRect{15,0,W,H}}){
        std::array<std::uint16_t,Pitch*H> actual{},expected{};for(unsigned i=0;i<actual.size();++i)actual[i]=expected[i]=std::uint16_t(i*237+1337);
        platform::renderer_platform::CampaignPlanetRequest request;
        request.pixels=actual.data();request.width=W;request.height=H;request.pitch=Pitch*2;request.left=clip.left;request.top=clip.top;request.right=clip.right;request.bottom=clip.bottom;
        request.center_x=8;request.center_y=7;request.geometry=&geometry;request.light=&light;request.width_mask=7;request.layer_count=layers;
        for(unsigned i=0;i<layers;++i){const auto kind=i?4:variant;const int offset=int(i)*3-4;request.layers[i]={texture[i].data(),TexW,TexH,TexPitch,kind==2?1:2,offset,palette[i].data(),kind};
            auto draw=kind==2?OKGR_Planet2_DrawAndLightClip_16:kind==3?OKGR_Planet3_DrawAndLightClip_16:OKGR_Planet4_DrawAndLightClip_16;
            draw(expected.data(),Pitch*2,&geometry,texture[i].data(),TexPitch,7,offset,&light,palette[i].data(),8,7,&clip);
        }
        matrixgame::campaign_planet::Packet packet;assert(packet.Build(request));
        if(!packet.output.empty()){
            auto reference=packet.output;const OkgfRect cropped{0,0,packet.width,packet.height};
            for(unsigned i=0;i<layers;++i){const auto& layer=request.layers[i];
                auto draw=layer.variant==2?OKGR_Planet2_DrawAndLightClip_16:layer.variant==3?OKGR_Planet3_DrawAndLightClip_16:OKGR_Planet4_DrawAndLightClip_16;
                draw(reference.data(),packet.pairs*4,&geometry,texture[i].data(),TexPitch,7,layer.map_offset,&light,palette[i].data(),8-packet.left,7-packet.top,&cropped);
            }
            Dispatch(program,packet);assert(packet.output==reference);packet.Publish(request);
        }
        if(actual!=expected){for(unsigned i=0;i<actual.size();++i)if(actual[i]!=expected[i]){std::fprintf(stderr,"mismatch case=%u pixel=%u actual=%04x expected=%04x\n",cases,i,actual[i],expected[i]);break;}return 1;}++cases;
    }
    glDeleteProgram(program);eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);eglDestroyContext(display,context);eglTerminate(display);
    std::printf("PASS %u full framebuffer equality cases: all three OKGF variants, clouds, clipping, pitch and odd widths\n",cases);
}
