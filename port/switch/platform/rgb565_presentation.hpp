// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "renderer_platform.hpp"
#include <stdexcept>
#include <thread>
#include <span>
namespace srhd_awa::platform::renderer_platform {
// A borrowed synchronous presenter on the UI thread. Never fall back to SDL
// after an installed native backend fails to upload, draw or present.
struct CampaignPlanetRequest;
struct CampaignAlphaRequest;
struct CampaignSpriteBatchRequest;
struct ArcadePolygonVertex { std::int32_t x, y; std::uint32_t argb; };
struct ArcadePolygonClip { std::int32_t left, top, right, bottom; };
class Rgb565Presenter {
public:
 virtual ~Rgb565Presenter()=default;
 virtual PresentationDiagnostics Present(const void*,int pitch,int width,int height)=0;
 virtual bool ArcadePolygonsEnabled() const noexcept { return false; }
 virtual bool CampaignPlanetsEnabled() const noexcept { return false; }
 virtual bool DrawCampaignPlanet(const CampaignPlanetRequest&) { return false; }
 virtual bool CampaignAlphaEnabled() const noexcept { return false; }
 virtual bool DrawCampaignAlpha(const CampaignAlphaRequest&) { return false; }
 virtual bool CampaignSpritesEnabled() const noexcept { return false; }
 virtual bool CampaignUiEnabled() const noexcept { return false; }
 virtual bool DrawCampaignSprites(const CampaignSpriteBatchRequest&) { return false; }
 virtual void* AllocateCampaignFrame(const void*,int,int,int) { return nullptr; }
 virtual bool ReleaseCampaignFrame(const void*,const void*) noexcept { return false; }
 virtual bool DrawArcadePolygons(void*,int,int,int,ArcadePolygonClip,
                                 std::span<const ArcadePolygonVertex>) { return false; }
 virtual bool PrepareLoadingProgress() { return true; }
 virtual void CompleteLoadingProgress() {}
};
namespace rgb565_detail {
inline Rgb565Presenter* presenter{};
inline std::thread::id owner{};
inline thread_local int screen{};
}
class Rgb565ScreenScope {
    int previous_ = rgb565_detail::screen;
public:
    explicit Rgb565ScreenScope(int screen) { rgb565_detail::screen = screen; }
    ~Rgb565ScreenScope() { rgb565_detail::screen = previous_; }
    Rgb565ScreenScope(const Rgb565ScreenScope&) = delete;
    Rgb565ScreenScope& operator=(const Rgb565ScreenScope&) = delete;
};
inline int CurrentRgb565Screen() noexcept { return rgb565_detail::screen; }
class Rgb565PresentationScope {
 Rgb565Presenter* presenter_;
public:
 explicit Rgb565PresentationScope(Rgb565Presenter& value):presenter_(&value){
  if(rgb565_detail::presenter)throw std::logic_error("RGB565 presenter already registered");
  rgb565_detail::owner=std::this_thread::get_id();rgb565_detail::presenter=presenter_;
 }
 ~Rgb565PresentationScope(){
  if(rgb565_detail::presenter!=presenter_ || rgb565_detail::owner!=std::this_thread::get_id())std::terminate();
  rgb565_detail::presenter=nullptr;rgb565_detail::owner={};
 }
 Rgb565PresentationScope(const Rgb565PresentationScope&)=delete;
 Rgb565PresentationScope& operator=(const Rgb565PresentationScope&)=delete;
};
inline Rgb565Presenter* CurrentRgb565Presenter(){
 if(rgb565_detail::presenter && rgb565_detail::owner!=std::this_thread::get_id())
  throw std::logic_error("RGB565 presentation on a foreign thread");
 return rgb565_detail::presenter;
}
}
