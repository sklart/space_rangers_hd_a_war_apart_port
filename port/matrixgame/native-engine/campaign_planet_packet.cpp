// SPDX-License-Identifier: GPL-2.0-or-later
#include "campaign_planet_packet.hpp"
#include "okgf.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <limits>
#include <stdexcept>
namespace srhd_awa::matrixgame::campaign_planet {
namespace {
constexpr unsigned HeaderWords=32, RowWords=4, LayerWords=6;
constexpr std::size_t MaxWords=8*1024*1024;
constexpr std::uint8_t cosine_light[4096]={
#include "../../../upstream/okgf/src/tables/planet_light_table.inc"
};
unsigned Append(std::vector<std::uint32_t>& data,const void* bytes,std::size_t size){
    const auto count=(size+3)/4;
    if(count>MaxWords-data.size())throw std::length_error("planet compute storage budget");
    const auto offset=unsigned(data.size());data.resize(data.size()+count);
    if(size)std::memcpy(data.data()+offset,bytes,size);
    return offset;
}
}
bool Packet::Build(const platform::renderer_platform::CampaignPlanetRequest& r){
    input.clear();output.clear();left=top=width=height=pairs=0;
    if(!r.pixels || !r.geometry || !r.light || r.width<=0 || r.height<=0 || r.width>8192 || r.height>8192 || r.pitch<r.width*2 ||
       !r.layer_count || r.layer_count>r.layers.size() || r.width_mask>=8192 || (r.width_mask&(r.width_mask+1)))return false;
    const auto& g=*static_cast<const OkgfPlanetTemplate*>(r.geometry);
    const auto& light=*static_cast<const OkgfLightBuffer*>(r.light);
    if(!g.scanlines || g.width<=0 || g.height<=0 || g.width>8192 || g.height>8192 || !light.pixels ||
       light.width<=0 || light.height<=0 || light.pitch_bytes<light.width)return false;
    const auto minx=std::int64_t(r.center_x)+g.origin_x,miny=std::int64_t(r.center_y)+g.origin_y;
    const auto l=std::max<std::int64_t>({0,r.left,minx}),t=std::max<std::int64_t>({0,r.top,miny});
    const auto rr=std::min<std::int64_t>({r.width,r.right,minx+g.width}),bb=std::min<std::int64_t>({r.height,r.bottom,miny+g.height});
    if(l>=rr || t>=bb)return true;
    left=int(l);top=int(t);width=int(rr-l);height=int(bb-t);pairs=(width+1)/2;
    if(std::size_t(pairs)*height>MaxWords)return false;
    input.resize(HeaderWords+std::size_t(height)*RowWords);
    input[0]=width;input[1]=height;input[2]=pairs;input[3]=r.layer_count;input[4]=HeaderWords;input[6]=r.width_mask;
    int min_source=std::numeric_limits<int>::max(),max_source=-1;
    for(int y=0;y<height;++y){
        const auto row=int(t-miny)+y;const auto& line=g.scanlines[row];
        if(line.pixel_count<0 || line.pixel_count>g.width || line.left_alpha_count<0 || line.opaque_count<0 ||
           line.left_alpha_count>line.pixel_count || line.opaque_count>line.pixel_count-line.left_alpha_count)return false;
        const auto x=std::int64_t(r.center_x)+line.dest_x;
        const auto first=std::max<std::int64_t>(0,l-x),end=std::min<std::int64_t>(line.pixel_count,rr-x);
        if(first>=end)continue;
        const auto light_y=std::int64_t(light.origin_y)+g.origin_y+row;
        const auto light_x=std::int64_t(light.origin_x)+line.dest_x;
        if(!line.samples || line.source_y<0 || light_y<0 || light_y>=light.height || light_x+first<0 || light_x+end>light.width)return false;
        if(std::size_t(end-first)>MaxWords-input.size())return false;
        const auto at=HeaderWords+std::size_t(y)*RowWords;
        input[at]=unsigned(x+first-l);input[at+1]=unsigned(end-first);input[at+2]=unsigned(input.size());input[at+3]=unsigned(line.source_y);
        min_source=std::min(min_source,line.source_y);max_source=std::max(max_source,line.source_y);
        const auto* light_row=light.pixels+std::size_t(light_y)*light.pitch_bytes;
        for(int i=int(first);i<end;++i){
            const auto& sample=line.samples[i];
            if(sample.edge_alpha63>63)return false;
            const bool edge=i<line.left_alpha_count || i>=line.left_alpha_count+line.opaque_count;
            const unsigned bucket=light_row[light_x+i]>>2;
            input.push_back(unsigned(sample.source_x)|(unsigned(sample.edge_alpha63)<<16)|(unsigned(edge)<<22)|(bucket<<23));
        }
    }
    if(max_source<0){input.clear();width=height=pairs=0;return true;}
    input[5]=Append(input,cosine_light,sizeof(cosine_light))*4;
    for(unsigned i=0;i<r.layer_count;++i){
        const auto& layer=r.layers[i];const unsigned bytes=layer.variant==2?1:2;
        if(!layer.pixels || !layer.palette || layer.variant<2 || layer.variant>4 || layer.bytes_per_pixel!=int(bytes) ||
           layer.width<=int(r.width_mask) || layer.height<=max_source || layer.pitch<int((r.width_mask+1)*bytes))return false;
        const auto size=std::uint64_t(max_source-min_source+1)*layer.pitch;
        if(size>4*MaxWords)return false;
        const auto at=8+i*LayerWords;
        input[at]=Append(input,static_cast<const std::uint8_t*>(layer.pixels)+std::size_t(min_source)*layer.pitch,size)*4;
        input[at+1]=layer.pitch;input[at+2]=min_source;input[at+3]=std::uint32_t(layer.map_offset);input[at+4]=layer.variant;
        input[at+5]=Append(input,layer.palette,256*64*sizeof(std::uint16_t))*4;
    }
    output.resize(std::size_t(pairs)*height);
    const auto* pixels=static_cast<const std::byte*>(r.pixels);
    for(int y=0;y<height;++y)std::memcpy(output.data()+std::size_t(y)*pairs,pixels+std::size_t(top+y)*r.pitch+std::size_t(left)*2,std::size_t(width)*2);
    return true;
}
void Packet::Publish(const platform::renderer_platform::CampaignPlanetRequest& r)const{
    auto* pixels=static_cast<std::byte*>(r.pixels);
    for(int y=0;y<height;++y)std::memcpy(pixels+std::size_t(top+y)*r.pitch+std::size_t(left)*2,output.data()+std::size_t(y)*pairs,std::size_t(width)*2);
}
}
