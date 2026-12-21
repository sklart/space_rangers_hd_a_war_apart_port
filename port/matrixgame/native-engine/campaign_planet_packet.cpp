// SPDX-License-Identifier: GPL-2.0-or-later
#include "campaign_planet_packet.hpp"
#include "campaign_destination.hpp"
#include "okgf.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <limits>
#include <stdexcept>
namespace srhd_awa::matrixgame::campaign_planet {
namespace {
constexpr unsigned HeaderWords=36, RowWords=4, LayerWords=6;
constexpr std::size_t MaxWords=8*1024*1024;
constexpr std::uint8_t cosine_light[4096]={
#include "../../../upstream/okgf/src/tables/planet_light_table.inc"
};
constexpr std::size_t PaletteBytes=256*64*sizeof(std::uint16_t);
std::size_t WordCount(std::size_t bytes){return (bytes+3)/4;}
unsigned Append(std::span<std::uint32_t> data,std::size_t& offset,const void* bytes,std::size_t size){
    const auto start=offset;
    if(size%4)data[start+WordCount(size)-1]=0;
    std::memcpy(data.data()+start,bytes,size);
    offset+=WordCount(size);
    return unsigned(start)*4;
}
}
bool Packet::Plan(const platform::renderer_platform::CampaignPlanetRequest& r){
    input_words=0;rows_.clear();left=top=width=height=pairs=0;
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
    rows_.resize(height);
    input_words=HeaderWords+std::size_t(height)*RowWords;
    min_source_=std::numeric_limits<int>::max();max_source_=-1;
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
        if(std::size_t(end-first)>MaxWords-input_words)return false;
        rows_[y]={int(first),int(end-first),int(x+first-l),row,int(light_y),input_words};
        input_words+=std::size_t(end-first);
        min_source_=std::min(min_source_,line.source_y);max_source_=std::max(max_source_,line.source_y);
    }
    if(max_source_<0){input_words=0;width=height=pairs=0;return true;}
    light_table_offset_=input_words;
    if(WordCount(sizeof(cosine_light))>MaxWords-input_words)return false;
    input_words+=WordCount(sizeof(cosine_light));
    for(unsigned i=0;i<r.layer_count;++i){
        const auto& layer=r.layers[i];const unsigned bytes=layer.variant==2?1:2;
        if(!layer.pixels || !layer.palette || layer.variant<2 || layer.variant>4 || layer.bytes_per_pixel!=int(bytes) ||
           layer.width<=int(r.width_mask) || layer.height<=max_source_ || layer.pitch<int((r.width_mask+1)*bytes))return false;
        const auto size=std::uint64_t(max_source_-min_source_+1)*layer.pitch;
        if(size>4*MaxWords)return false;
        const auto words=WordCount(size)+WordCount(PaletteBytes);
        if(words>MaxWords-input_words)return false;
        input_words+=words;
    }
    return true;
}
bool Packet::Pack(const platform::renderer_platform::CampaignPlanetRequest& r,std::span<std::uint32_t> input)const{
    if(input.size()!=input_words || !input_words)return false;
    const auto& g=*static_cast<const OkgfPlanetTemplate*>(r.geometry);
    const auto& light=*static_cast<const OkgfLightBuffer*>(r.light);
    std::fill_n(input.begin(),HeaderWords+std::size_t(height)*RowWords,0);
    input[0]=width;input[1]=height;input[2]=pairs;input[3]=r.layer_count;input[4]=HeaderWords;input[6]=r.width_mask;
    for(int y=0;y<height;++y){
        const auto& row=rows_[y];
        if(!row.count)continue;
        const auto& line=g.scanlines[row.geometry_y];
        const auto at=HeaderWords+std::size_t(y)*RowWords;
        input[at]=row.dest_x;input[at+1]=row.count;input[at+2]=unsigned(row.offset);input[at+3]=line.source_y;
        const auto* light_row=light.pixels+std::size_t(row.light_y)*light.pitch_bytes;
        const auto light_x=std::int64_t(light.origin_x)+line.dest_x;
        for(int i=0;i<row.count;++i){
            const auto index=row.first+i;
            const auto& sample=line.samples[index];
            if(sample.edge_alpha63>63)return false;
            const bool edge=index<line.left_alpha_count || index>=line.left_alpha_count+line.opaque_count;
            const unsigned bucket=light_row[light_x+index]>>2;
            input[row.offset+i]=unsigned(sample.source_x)|(unsigned(sample.edge_alpha63)<<16)|(unsigned(edge)<<22)|(bucket<<23);
        }
    }
    auto offset=light_table_offset_;
    input[5]=Append(input,offset,cosine_light,sizeof(cosine_light));
    for(unsigned i=0;i<r.layer_count;++i){
        const auto& layer=r.layers[i];
        const auto size=std::size_t(max_source_-min_source_+1)*layer.pitch;
        const auto at=8+i*LayerWords;
        input[at]=Append(input,offset,static_cast<const std::uint8_t*>(layer.pixels)+std::size_t(min_source_)*layer.pitch,size);
        input[at+1]=layer.pitch;input[at+2]=min_source_;input[at+3]=std::uint32_t(layer.map_offset);input[at+4]=layer.variant;
        input[at+5]=Append(input,offset,layer.palette,PaletteBytes);
    }
    return offset==input.size();
}
void Packet::ReadDestination(const platform::renderer_platform::CampaignPlanetRequest& r,std::span<std::uint32_t> output)const{
    campaign_destination::Read(output,r.pixels,r.pitch,left,top,width,height);
}
void Packet::Publish(const platform::renderer_platform::CampaignPlanetRequest& r,std::span<const std::uint32_t> output)const{
    campaign_destination::Publish(output,r.pixels,r.pitch,left,top,width,height);
}
}
