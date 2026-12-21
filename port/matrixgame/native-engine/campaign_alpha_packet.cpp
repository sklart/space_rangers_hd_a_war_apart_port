// SPDX-License-Identifier: GPL-2.0-or-later
#include "campaign_alpha_packet.hpp"
#include "campaign_destination.hpp"
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <limits>
namespace srhd_awa::matrixgame::campaign_alpha {
namespace renderer=platform::renderer_platform;
namespace {
constexpr unsigned HeaderWords=12, MaxExtent=8192, MaxWords=8*1024*1024;
bool ValidRect(int x,int y,int width,int height,int buffer_width,int buffer_height,int pitch,unsigned bpp){
    return x>=0 && y>=0 && width>0 && height>0 && buffer_width>0 && buffer_height>0 &&
        buffer_width<=int(MaxExtent) && buffer_height<=int(MaxExtent) &&
        std::int64_t(x)+width<=buffer_width && std::int64_t(y)+height<=buffer_height &&
        std::int64_t(buffer_width)*bpp<=pitch;
}
bool Overlap(const void* a,std::size_t a_size,const void* b,std::size_t b_size){
    const auto av=reinterpret_cast<std::uintptr_t>(a),bv=reinterpret_cast<std::uintptr_t>(b);
    return av<=bv?bv-av<a_size:av-bv<b_size;
}
}
bool Packet::Plan(const renderer::CampaignAlphaRequest& r){
    input_words=row_words=0;pairs=height=0;
    if(!r.destination || !r.source || unsigned(r.mode)>unsigned(renderer::CampaignAlphaMode::Atmosphere))return false;
    const unsigned bpp=r.mode==renderer::CampaignAlphaMode::Bgra?4:1;
    if(bpp==1 && !r.palette)return false;
    if(!ValidRect(r.dest_x,r.dest_y,r.width,r.height,r.dest_width,r.dest_height,r.dest_pitch,2) ||
       !ValidRect(r.source_x,r.source_y,r.width,r.height,r.source_width,r.source_height,r.source_pitch,bpp))return false;
    const auto* src=static_cast<const std::byte*>(r.source)+std::size_t(r.source_y)*r.source_pitch+std::size_t(r.source_x)*bpp;
    const auto* dst=static_cast<const std::byte*>(r.destination)+std::size_t(r.dest_y)*r.dest_pitch+std::size_t(r.dest_x)*2;
    if(Overlap(src,std::size_t(r.height-1)*r.source_pitch+std::size_t(r.width)*bpp,
               dst,std::size_t(r.height-1)*r.dest_pitch+std::size_t(r.width)*2))return false;
    if(r.palette && Overlap(r.palette,256*4,dst,std::size_t(r.height-1)*r.dest_pitch+std::size_t(r.width)*2))return false;
    const auto source_row=std::size_t(r.width)*bpp;
    row_words=(source_row+3)/4;
    const auto palette_words=bpp==1?256u:0u;
    pairs=(unsigned(r.width)+1)/2;height=r.height;
    if(HeaderWords+row_words*height+palette_words>MaxWords || std::size_t(pairs)*height>MaxWords)return false;
    input_words=HeaderWords+row_words*height+palette_words;
    return true;
}
void Packet::Pack(const renderer::CampaignAlphaRequest& r,std::span<std::uint32_t> input)const{
    const unsigned bpp=r.mode==renderer::CampaignAlphaMode::Bgra?4:1;
    const auto source_row=std::size_t(r.width)*bpp;
    const auto* src=static_cast<const std::byte*>(r.source)+std::size_t(r.source_y)*r.source_pitch+std::size_t(r.source_x)*bpp;
    input[0]=r.width;input[1]=height;input[2]=pairs;input[3]=unsigned(r.mode);input[4]=row_words*4;input[5]=HeaderWords*4;
    input[6]=HeaderWords+row_words*height;input[7]=0;
    std::fill_n(input.begin()+8,4,0);
    for(unsigned y=0;y<height;++y){
        auto* row=input.data()+HeaderWords+std::size_t(y)*row_words;
        if(source_row%4)row[row_words-1]=0;
        std::memcpy(row,src+std::size_t(y)*r.source_pitch,source_row);
    }
    if(bpp==1)std::memcpy(input.data()+input[6],r.palette,256*4);
}
void Packet::ReadDestination(const renderer::CampaignAlphaRequest& r,std::span<std::uint32_t> output)const{
    campaign_destination::Read(output,r.destination,r.dest_pitch,r.dest_x,r.dest_y,r.width,r.height);
}
void Packet::Publish(const renderer::CampaignAlphaRequest& r,std::span<const std::uint32_t> output)const{
    campaign_destination::Publish(output,r.destination,r.dest_pitch,r.dest_x,r.dest_y,r.width,r.height);
}
}
