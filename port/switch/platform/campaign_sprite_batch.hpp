// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "rgb565_presentation.hpp"
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <utility>
#include <vector>

namespace srhd_awa::platform::renderer_platform {
enum class CampaignSpriteMode : unsigned {
    Word, IndexedWord, IndexedPremultiplied, PaletteAlpha,
    MaskWord, MaskAlpha, PixelAlpha, RawWord, PaletteWord, BgraAlpha,
    ScaleWord, AddWord, HalfWord, SolidWord, IndexedOpacityWord, IndexedOpacityPremultiplied,
    AlphaSolid64, AlphaSolid128, ShadowPixel
};
struct CampaignSpritePlane {
    CampaignSpriteMode mode{};
    int x{},y{};
    ArcadePolygonClip clip{}; // exclusive right and bottom
    std::span<const std::uint8_t> data;
    int source_width{},source_height{},source_pitch{};
    std::span<const std::uint8_t> palette;
    std::uint16_t color{};
    std::uint8_t alpha{};
    std::uint8_t shadow_shift{};
};
// Original renderer reference for both GI RLE planes and rotated ship images.
void DrawOriginalCampaignSprite(const CampaignSpritePlane&,void*,int,int,int);
inline std::span<const std::uint8_t> CampaignRleBytes(const void* data){
    if(!data)return {};
    std::uint32_t commands{};std::memcpy(&commands,data,sizeof(commands));
    if(commands>2*1024*1024-16)return {};
    return {static_cast<const std::uint8_t*>(data),std::size_t(commands)+16};
}
struct CampaignSpriteBatchRequest {
    void* pixels{};
    int width{},height{},pitch{};
    std::span<const CampaignSpritePlane> planes;
    using ReferenceDraw=void(*)(const CampaignSpritePlane&,void*,int,int,int);
    ReferenceDraw reference_draw{};
    bool ui{};
};
// Reproduce OKGF's clipped RGB565 line walker. Clipping is performed by
// the caller using the original OKGR_Line_Clip. The first alpha pixel is solid.
inline std::size_t CampaignLinePlanes(std::span<CampaignSpritePlane> planes,int x,int y,int x2,int y2,
                                      std::uint16_t color,bool blend,std::uint8_t alpha,int phase=-1){
    static constexpr std::uint8_t phase_alpha[360]={
#include "../../../upstream/okgf/src/tables/line_alpha_table.inc"
    };
    const auto dx=std::int64_t(x2)-x,dy=std::int64_t(y2)-y;
    const int sx=dx<0?-1:1,sy=dy<0?-1:1;
    const auto ax=dx*sx,ay=dy*sy;
    const bool steep=ay>ax;
    const auto major=steep?ay:ax,minor=steep?ax:ay;
    if(major>=std::int64_t(planes.size()) || phase>=360)return 0;
    auto error=2*minor-major;
    for(std::int64_t i=0;i<=major;++i){
        planes[i]={phase>=0 || (blend && i)?CampaignSpriteMode::PixelAlpha:CampaignSpriteMode::SolidWord,
            x,y,{x,y,x+1,y+1},{},1,1,0,{},color,phase>=0?phase_alpha[phase]:alpha};
        if(i==major)break;
        if(steep)y+=sy;else x+=sx;
        if(error>0){if(steep)x+=sx;else y+=sy;error+=2*(minor-major);}
        else error+=2*minor;
        if(phase>=0){phase+=20;if(phase>=360)phase-=360;}
    }
    return std::size_t(major+1);
}

// The original renderer owns the scope and flushes before accessing its RGB565
// buffer. Encoded planes are copied because the resource cache may replace a GI
// frame before the following control finishes drawing.
class CampaignSpriteScope {
    struct OwnedPlane {CampaignSpritePlane plane;std::size_t offset{},size{},palette_size{};};
    static inline thread_local CampaignSpriteScope* current_{};
    CampaignSpriteScope* previous_{};
    Rgb565Presenter* presenter_{};
    void* owner_{};
    CampaignSpriteBatchRequest request_;
    std::vector<OwnedPlane> owned_;
    std::vector<CampaignSpritePlane> views_;
    std::vector<std::uint8_t> bytes_;
    bool queue_allowed_{};
    bool space_{};
    bool UiEnabled()const noexcept{return presenter_ && presenter_->CampaignUiEnabled();}
    bool Enabled()const noexcept{return presenter_ && ((space_ && presenter_->CampaignSpritesEnabled()) || UiEnabled());}
public:
    CampaignSpriteScope(void* owner,void* pixels,int width,int height,int pitch,bool enabled,bool space=true)
        :previous_(current_),owner_(owner),request_{pixels,width,height,pitch,{},{}},space_(space) {
        if(enabled && !previous_)presenter_=CurrentRgb565Presenter();
        if(Enabled())current_=this;
    }
    ~CampaignSpriteScope(){if(current_==this)current_=previous_;}
    CampaignSpriteScope(const CampaignSpriteScope&)=delete;
    static CampaignSpriteScope* For(void* owner){return current_ && current_->owner_==owner?current_:nullptr;}
    static CampaignSpriteScope* QueueFor(void* owner){auto* scope=For(owner);return scope && scope->queue_allowed_?scope:nullptr;}
    static CampaignSpriteScope* ShipFor(void* owner){auto* scope=QueueFor(owner);return scope && scope->space_ && scope->presenter_->CampaignSpritesEnabled()?scope:nullptr;}
    static CampaignSpriteScope* UiFor(void* owner,const void* pixels,int pitch){
        auto* scope=For(owner);return scope && scope->UiEnabled() && scope->request_.pixels==pixels && scope->request_.pitch==pitch?scope:nullptr;
    }
    bool Contains(const ArcadePolygonClip& clip)const noexcept{
        return clip.left>=0 && clip.top>=0 && clip.right<=request_.width && clip.bottom<=request_.height && clip.left<clip.right && clip.top<clip.bottom;
    }
    static void FlushFor(void* owner){if(auto* scope=For(owner))scope->Flush();}
    static void InvalidateFor(void* owner){if(auto* scope=For(owner)){scope->Flush();scope->owner_=nullptr;}}
    bool BeginControl(bool supported){const bool previous=queue_allowed_;if(!supported)Flush();queue_allowed_=supported;return previous;}
    void EndControl(bool supported,bool previous){if(!supported)Flush();queue_allowed_=previous;}
    bool Queue(std::span<const CampaignSpritePlane> planes,CampaignSpriteBatchRequest::ReferenceDraw reference){
        constexpr std::size_t MaxBytes=2*1024*1024;
        const std::size_t max_planes=UiEnabled()?256:24;
        if(planes.empty())return true;
        if(planes.size()>max_planes)return false;
        std::size_t bytes=0;
        for(const auto& plane:planes){
            // Large rotated images already have an individual GPU pass.
            if(plane.mode==CampaignSpriteMode::PaletteAlpha && std::uint64_t(plane.source_width)*plane.source_height>=32768)return false;
            if(plane.data.size()>MaxBytes-bytes)return false;bytes+=plane.data.size();
            if(plane.palette.size()>MaxBytes-bytes)return false;bytes+=plane.palette.size();
        }
        if(owned_.size()+planes.size()>max_planes || bytes_.size()+bytes>MaxBytes)Flush();
        if(!Enabled())return false;
        if(request_.reference_draw && request_.reference_draw!=reference)Flush();
        request_.reference_draw=reference;
        // Reserve the complete frame before publishing any of its planes.
        try {
            owned_.reserve(max_planes);views_.reserve(max_planes);
            if(bytes_.capacity()<bytes_.size()+bytes)bytes_.reserve(std::max(bytes_.size()+bytes,std::min(MaxBytes,2*bytes_.capacity())));
        }catch(...){return false;}
        for(const auto& plane:planes){
            owned_.push_back({plane,bytes_.size(),plane.data.size(),plane.palette.size()});
            if(!plane.data.empty())bytes_.insert(bytes_.end(),plane.data.begin(),plane.data.end());
            if(!plane.palette.empty())bytes_.insert(bytes_.end(),plane.palette.begin(),plane.palette.end());
        }
        request_.ui=UiEnabled();
        return true;
    }
    void Flush(){
        if(owned_.empty())return;
        views_.clear();
        for(auto& plane:owned_){
            plane.plane.data=std::span<const std::uint8_t>(bytes_).subspan(plane.offset,plane.size);
            plane.plane.palette=std::span<const std::uint8_t>(bytes_).subspan(plane.offset+plane.size,plane.palette_size);
            views_.push_back(plane.plane);
        }
        request_.planes=views_;
        const auto start=std::chrono::steady_clock::now();
        const bool gpu=presenter_->DrawCampaignSprites(request_);
        if(!gpu)
            for(const auto& plane:views_)request_.reference_draw(plane,request_.pixels,request_.pitch,0,0);
        struct Totals {std::uint64_t batches{},planes{},ships{},glyphs{},effects{},us{};};
        static Totals totals[2]{};
        static auto window=start;
        const auto end=std::chrono::steady_clock::now();
        auto& t=totals[gpu?1:0];++t.batches;t.planes+=views_.size();
        t.ships+=std::count_if(views_.begin(),views_.end(),[](const auto& plane){return plane.mode==CampaignSpriteMode::PaletteAlpha;});
        t.glyphs+=std::count_if(views_.begin(),views_.end(),[](const auto& plane){return plane.mode==CampaignSpriteMode::MaskWord || plane.mode==CampaignSpriteMode::MaskAlpha;});
        t.effects+=std::count_if(views_.begin(),views_.end(),[](const auto& plane){return plane.mode==CampaignSpriteMode::PixelAlpha || plane.mode==CampaignSpriteMode::ShadowPixel;});
        t.us+=std::chrono::duration_cast<std::chrono::microseconds>(end-start).count();
        if(end-window>=std::chrono::seconds(5)){
            for(unsigned i=0;i<2;++i){const auto& m=totals[i];if(!m.batches)continue;
                std::fprintf(stderr,"[CAMPAIGN_SPRITE_BATCH] mode=%s batches=%llu planes=%llu ship_planes=%llu glyph_planes=%llu effect_pixels=%llu flush_us=%llu\n",
                    i?"gpu":"cpu",(unsigned long long)m.batches,(unsigned long long)m.planes,(unsigned long long)m.ships,(unsigned long long)m.glyphs,(unsigned long long)m.effects,(unsigned long long)m.us);
            }
            window=end;totals[0]={};totals[1]={};
        }
        request_.planes={};owned_.clear();views_.clear();bytes_.clear();
    }
};
}
