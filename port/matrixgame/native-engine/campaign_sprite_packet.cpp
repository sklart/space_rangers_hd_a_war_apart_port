// SPDX-License-Identifier: GPL-2.0-or-later
#include "campaign_sprite_packet.hpp"
#include "campaign_destination.hpp"
#include <algorithm>
#include <cstring>

namespace srhd_awa::matrixgame::campaign_sprite {
namespace r=platform::renderer_platform;
namespace {
constexpr std::size_t Header=12,Descriptor=5,MaxWords=2*1024*1024;
constexpr unsigned Tile=16;
bool Constant(r::CampaignSpriteMode mode){
    using Mode=r::CampaignSpriteMode;
    return mode==Mode::SolidWord || mode==Mode::PixelAlpha || mode==Mode::AlphaSolid64 || mode==Mode::AlphaSolid128 || mode==Mode::ShadowPixel;
}
std::uint32_t Load(const std::uint8_t* source,unsigned size){
    std::uint32_t value=0;std::memcpy(&value,source,size);return value;
}
}
bool Packet::Plan(const r::CampaignSpriteBatchRequest& request){
    planes_.clear();input_words=covered_pixels=0;left=top=width=height=pairs=0;
    if(!request.pixels || request.width<=0 || request.height<=0 || request.width>8192 || request.height>8192 ||
       request.pitch<request.width*2 || request.planes.empty() || request.planes.size()>(request.ui?256u:24u))return false;
    int right=0,bottom=0;left=request.width;top=request.height;
    std::size_t area=0,stored_words=0;
    for(std::size_t i=0;i<request.planes.size();++i){
        const auto& p=request.planes[i];
        using Mode=r::CampaignSpriteMode;
        if(unsigned(p.mode)>unsigned(Mode::ShadowPixel))return false;
        const bool solid=Constant(p.mode);
        const bool raw=p.mode==Mode::PaletteAlpha || p.mode==Mode::RawWord || p.mode==Mode::PaletteWord || p.mode==Mode::BgraAlpha;
        if(p.mode==Mode::AddWord && (request.pitch%4 || reinterpret_cast<std::uintptr_t>(request.pixels)%4))return false;
        if(raw || solid){
            if(p.source_width<=0 || p.source_height<=0)return false;
            if(raw){
                const unsigned bpp=p.mode==Mode::RawWord?2u:p.mode==Mode::BgraAlpha?4u:1u;
                if(p.source_pitch<=0 || (p.mode!=Mode::BgraAlpha && std::uint64_t(p.source_width)*bpp>unsigned(p.source_pitch)) ||
                   std::uint64_t(p.source_pitch)*(p.source_height-1)+std::uint64_t(p.source_width)*bpp>p.data.size())return false;
                if(p.mode==Mode::PaletteAlpha && p.palette.size()!=1024)return false;
                if(p.mode==Mode::PaletteWord && p.palette.size()!=512)return false;
            }
        }else if(p.data.size()<16)return false;
        const auto w=raw||solid?unsigned(p.source_width):Load(p.data.data()+4,4),h=raw||solid?unsigned(p.source_height):Load(p.data.data()+8,4);
        if(!w || !h || w>8192 || h>8192)return false;
        const int l=std::max({0,p.x,p.clip.left}),t=std::max({0,p.y,p.clip.top});
        const auto rr=std::min<std::int64_t>({request.width,p.clip.right,std::int64_t(p.x)+w});
        const auto bb=std::min<std::int64_t>({request.height,p.clip.bottom,std::int64_t(p.y)+h});
        if(l>=rr || t>=bb)continue;
        const auto size=std::size_t(rr-l)*std::size_t(bb-t);
        if(size>MaxWords-area)return false;
        planes_.push_back({i,stored_words,l,t,int(rr),int(bb),int(w),int(h)});area+=size;
        if(!solid)stored_words+=size;
        left=std::min(left,l);top=std::min(top,t);right=std::max(right,int(rr));bottom=std::max(bottom,int(bb));
    }
    if(planes_.empty() || (!request.ui && (planes_.size()<2 || area<4096)) ||
       (request.ui && area<256 && planes_.size()<32))return false;
    covered_pixels=area;
    // Both halves of a packed word use the same tile and plane order. This
    // also preserves the original paired DWORD-addition rule for GI masks.
    left&=~1;
    width=right-left;height=bottom-top;pairs=(width+1)/2;
    // Avoid dispatching over an almost empty bounding rectangle.
    if(std::size_t(width)*height>area*(request.ui?32u:3u) || std::size_t(pairs)*height>MaxWords)return false;
    tile_columns_=(unsigned(width)+Tile-1)/Tile;
    const unsigned tile_rows=(unsigned(height)+Tile-1)/Tile;
    tile_offsets_.assign(std::size_t(tile_columns_)*tile_rows+1,0);
    const auto visit_tiles=[&](const Plane& plane,auto visit){
        const unsigned x0=unsigned(plane.left-left)/Tile,x1=unsigned(plane.right-1-left)/Tile;
        const unsigned y0=unsigned(plane.top-top)/Tile,y1=unsigned(plane.bottom-1-top)/Tile;
        for(unsigned y=y0;y<=y1;++y)for(unsigned x=x0;x<=x1;++x)visit(std::size_t(y)*tile_columns_+x);
    };
    for(const auto& plane:planes_)visit_tiles(plane,[&](std::size_t tile){++tile_offsets_[tile+1];});
    for(std::size_t i=1;i<tile_offsets_.size();++i)tile_offsets_[i]+=tile_offsets_[i-1];
    pixels_offset_=Header+planes_.size()*Descriptor+tile_offsets_.size()+tile_offsets_.back();
    if(pixels_offset_>MaxWords || stored_words>MaxWords-pixels_offset_)return false;
    tile_indices_.resize(tile_offsets_.back());tile_cursors_=tile_offsets_;
    for(unsigned i=0;i<planes_.size();++i)visit_tiles(planes_[i],[&](std::size_t tile){tile_indices_[tile_cursors_[tile]++]=i;});
    input_words=pixels_offset_+stored_words;
    return input_words<=MaxWords;
}
bool Packet::Pack(const r::CampaignSpriteBatchRequest& request,std::span<std::uint32_t> input)const{
    if(input.size()!=input_words || !input_words)return false;
    input[0]=width;input[1]=height;input[2]=pairs;input[3]=planes_.size();
    std::fill_n(input.begin()+4,4,0);
    const auto tile_offset=Header+planes_.size()*Descriptor,index_offset=tile_offset+tile_offsets_.size();
    const auto data_offset=pixels_offset_;
    input[8]=tile_columns_;input[9]=unsigned((height+Tile-1)/Tile);input[10]=tile_offset;input[11]=index_offset;
    std::copy(tile_offsets_.begin(),tile_offsets_.end(),input.begin()+tile_offset);
    std::copy(tile_indices_.begin(),tile_indices_.end(),input.begin()+index_offset);
    std::fill(input.begin()+data_offset,input.end(),0);
    for(std::size_t i=0;i<planes_.size();++i){
        const auto& q=planes_[i];const auto& p=request.planes[q.source];
        const auto stride=q.right-q.left;
        const auto at=Header+i*Descriptor;
        input[at]=q.left-left;input[at+1]=q.top-top;input[at+2]=stride;input[at+3]=q.bottom-q.top;
        input[at+4]=data_offset+q.offset;
        using Mode=r::CampaignSpriteMode;
        if(Constant(p.mode)){
            auto operation=p.mode==Mode::SolidWord?0x40000000u:p.mode==Mode::AlphaSolid64?0x00400000u:
                p.mode==Mode::AlphaSolid128?0x00800000u:0x10000000u|(unsigned(p.alpha>>2)<<16);
            if(p.mode==Mode::ShadowPixel)operation|=0x00400000u|(std::min<unsigned>(p.shadow_shift,6)<<23);
            input[at+4]=0x80000000u|operation|p.color;
            continue;
        }
        if(p.mode==Mode::PaletteAlpha || p.mode==Mode::RawWord || p.mode==Mode::PaletteWord || p.mode==Mode::BgraAlpha){
            const unsigned bpp=p.mode==Mode::RawWord?2u:p.mode==Mode::BgraAlpha?4u:1u;
            for(int y=q.top;y<q.bottom;++y)for(int x=q.left;x<q.right;++x){
                const auto address=std::size_t(std::int64_t(y)-p.y)*p.source_pitch+std::size_t(std::int64_t(x)-p.x)*bpp;
                auto value=Load(p.data.data()+address,bpp);
                if(p.mode==Mode::RawWord)value|=0x40000000u;
                else if(p.mode==Mode::PaletteWord)value=0x40000000u|Load(p.palette.data()+2*value,2);
                else{
                    const auto color=p.mode==Mode::PaletteAlpha?Load(p.palette.data()+4*value,4):value;
                    const auto a=color>>26;
                    if(!a)continue;
                    const auto r=p.mode==Mode::PaletteAlpha?color&255u:(color>>16)&255u;
                    const auto b=p.mode==Mode::PaletteAlpha?(color>>16)&255u:color&255u;
                    const auto rgb=((r&248u)<<8)|(((color>>8)&252u)<<3)|(b>>3);
                    value=0x20000000u|(a<<16)|rgb;
                }
                input[data_offset+q.offset+std::size_t(y-q.top)*stride+std::size_t(x-q.left)]=value;
            }
            continue;
        }
        const bool opacity=p.mode==Mode::IndexedOpacityWord || p.mode==Mode::IndexedOpacityPremultiplied;
        const bool alpha=p.mode==Mode::IndexedPremultiplied || p.mode==Mode::IndexedOpacityPremultiplied;
        const bool indexed=p.mode==Mode::IndexedWord || alpha || opacity;
        const unsigned palette_count=indexed?(p.data[12]?p.data[12]:256):0;
        const unsigned palette_stride=alpha?4:2;
        const std::size_t start=16+palette_count*palette_stride;
        const auto commands=Load(p.data.data(),4);
        if(start>p.data.size() || commands>p.data.size()-start)return false;
        auto cursor=start;const auto end=start+commands;
        const unsigned literal_stride=p.mode==Mode::MaskWord?0u:indexed || p.mode==Mode::MaskAlpha || p.mode==Mode::ScaleWord?1u:2u;
        for(int y=0;y<q.height;++y){
            int x=0;
            for(;;){
                if(cursor==end)return false;
                const unsigned command=p.data[cursor++];
                if(command==128){if(x)return false;break;}
                if(command==0){if(x!=q.width)return false;break;}
                const unsigned count=command&127;
                if(count>unsigned(q.width-x))return false;
                if(command&128){
                    const auto bytes=count*literal_stride;
                    if(bytes>end-cursor)return false;
                    const auto py=std::int64_t(p.y)+y;
                    if(py>=q.top && py<q.bottom){
                        const auto px=std::int64_t(p.x)+x;
                        const auto first=std::max<std::int64_t>(0,q.left-px),last=std::min<std::int64_t>(count,q.right-px);
                        // The native two-pixel run adds a DWORD even at an odd
                        // x. A row-owned dispatch preserves the cross-word carry.
                        if(p.mode==Mode::AddWord && last-first==2 && ((px+first)&1))input[9]|=0x80000000u;
                        const auto pair_start=first+((last-first>2 && ((px+first)&1))?1:0);
                        const auto pair_end=pair_start+((std::max<std::int64_t>(0,last-pair_start)/2)*2);
                        for(auto j=first;j<last;++j){
                            auto value=Load(p.data.data()+cursor+j*literal_stride,literal_stride);
                            if(indexed){if(value>=palette_count)return false;value=Load(p.data.data()+16+value*palette_stride,palette_stride);}
                            if(alpha && (value>>16)>63)return false;
                            if(p.mode==Mode::MaskWord)value=0x40000000u|p.color;
                            else if(p.mode==Mode::MaskAlpha)value=0x10000000u|((value>>2)<<16)|p.color;
                            else if(p.mode==Mode::ScaleWord){if(value>63)return false;value=0x01000000u|(value<<16);}
                            else if(p.mode==Mode::HalfWord)value|=0x00800000u;
                            else if(p.mode==Mode::AddWord){
                                value|=j>=pair_start && j<pair_end?((j-pair_start)&1?0x02000000u:0x04000000u):0x08000000u;
                            }else if(opacity){
                                const unsigned front=p.alpha>>2;
                                const unsigned inverse=alpha?63u-((63u-(value>>16))*front+31u)/63u:63u-front;
                                value=0xc0000000u|(value&65535u)|(front<<16)|(inverse<<22);
                            }else value|=alpha?0x80000000u:0x40000000u;
                            input[data_offset+q.offset+std::size_t(py-q.top)*stride+std::size_t(px+j-q.left)]=value;
                        }
                    }
                    cursor+=bytes;
                }
                x+=count;
            }
        }
        if(cursor!=end)return false;
    }
    return true;
}
void Packet::ReadDestination(const r::CampaignSpriteBatchRequest& request,std::span<std::uint32_t> output)const{
    campaign_destination::Read(output,request.pixels,request.pitch,left,top,width,height);
}
void Packet::Publish(const r::CampaignSpriteBatchRequest& request,std::span<const std::uint32_t> output)const{
    campaign_destination::Publish(output,request.pixels,request.pitch,left,top,width,height);
}
}
