// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "legacy_texture_backend.hpp"
#include "texture_residency.hpp"
#include <functional>
#include <memory>
#include <span>
#include <vector>
#include <array>
namespace srhd_awa::matrixgame::native_texture {
inline constexpr platform3g::DeviceResult OutOfMemory=static_cast<std::int32_t>(0x8007000eu);
inline constexpr platform3g::DeviceResult OutOfVideoMemory=static_cast<std::int32_t>(0x8876017cu);
struct Image {virtual ~Image()=default;};
struct Level {
    std::uint32_t width{},height{},pitch{},rows{};
    std::vector<std::byte> bytes;
    bool locked{},read_only{}; // Change locked through Texture::SetLevelLocked.
};
struct Session;
struct Texture {
    std::shared_ptr<Session> session;
    std::uint32_t format{},pool{},usage{},priority{};
    std::vector<Level> levels;
    std::shared_ptr<Image> image;
    bool dirty{true},render_initialized{};
    bool streaming_canvas{};
    bool external_canvas_pixels{};
    std::uint64_t last_use{};
    void SetLevelLocked(std::size_t level,bool locked){
        auto& current=levels.at(level).locked;
        if(current==locked)return;
        if(locked)++locked_levels_;
        else --locked_levels_;
        current=locked;
    }
    bool HasLockedLevels()const noexcept{return locked_levels_!=0;}
    bool CanRefreshCanvasImage()const noexcept {
        return streaming_canvas && format==23 && pool==1 && !usage && levels.size()==1 &&
               !HasLockedLevels() && image.use_count()==1;
    }
private:
    std::size_t locked_levels_{};
};
// Borrow fields that contain device-owned shared_ptr references. Never retain
// the resources, allocate, or infer ownership from a raw pointer alone. The
// ledger lives only for one quiescent, single-render-thread Reset query.
class DeviceReferences {
    std::array<const std::shared_ptr<Texture>*,16> fields_{};
    unsigned count_{};bool denied_{};
public:
    void Add(const std::shared_ptr<Texture>& field)noexcept{
        if(!field)return;for(unsigned i=0;i<count_;++i)if(fields_[i]==&field)return;
        if(count_==fields_.size()){denied_=true;return;}fields_[count_++]=&field;
    }
    void Add(std::shared_ptr<Texture>&&)=delete;
    void Deny()noexcept{denied_=true;}
    bool Denied()const noexcept{return denied_;}
    unsigned Count(const std::shared_ptr<Texture>& value)const noexcept{
        unsigned result=0;for(unsigned i=0;i<count_;++i){const auto& field=*fields_[i];
            result+=field.get()==value.get() && !field.owner_before(value) && !value.owner_before(field);}
        return result;
    }
};
struct Session {
    std::function<std::shared_ptr<Image>(const Texture&)> upload;
    std::function<std::shared_ptr<Image>(const Texture&,std::span<const std::byte>,int)> upload_canvas;
    std::vector<std::weak_ptr<Texture>> textures;
    std::uint64_t residency_clock{},managed_evictions{};
    // CPU mip data and handles survive eviction. Image references held by
    // recorded/in-flight draws, surfaces or callers pin that exact GPU version.
    bool EvictManaged(const Texture* exclude);
    bool DefaultResourcesLive()const noexcept{
        for(const auto& weak:textures)if(auto texture=weak.lock();texture && texture->pool==0)return true;
        return false;
    }
    bool ExternalDefaultResourcesLive(const DeviceReferences& device)const noexcept{
        if(device.Denied())return true;
        for(const auto& weak:textures)if(auto texture=weak.lock();texture && texture->pool==0)
            if(texture.use_count()>1+device.Count(texture))return true;
        return false;
    }
    void Invalidate()noexcept;
    void Shutdown()noexcept;
};
class Provider {
public:virtual ~Provider()=default;
    virtual std::shared_ptr<Session> TextureSession()=0;
};
// Registered opaque native tokens travel through the original pointer fields.
// They have NO COM vtable and are never dereferenced as IDirect3DTexture9.
std::shared_ptr<Texture> Find(void*);
std::size_t HandleCount()noexcept;
void Release(void*)noexcept;
void Preload(void*);
std::shared_ptr<Image> Resident(const std::shared_ptr<Texture>&,bool use_lock_summary=false);
// Tight mip rows are required by the deko copyBufferToImage transfer contract.
void ValidateUpload(const Texture&,bool external_canvas=false);
std::uint32_t Priority(void*,std::uint32_t);
std::uint32_t Levels(void*);
platform3g::DeviceResult Describe(void*,std::uint32_t,legacy_texture::LevelDesc*);
platform3g::DeviceResult Lock(void*,std::uint32_t,legacy_texture::LockedRect*,const legacy_texture::TextureRect*,std::uint32_t);
platform3g::DeviceResult Unlock(void*,std::uint32_t);
platform3g::DeviceResult Create(std::shared_ptr<Session>,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,IDirect3DTexture9**);
platform3g::DeviceResult CreateCanvas(std::shared_ptr<Session>,std::uint32_t width,std::uint32_t height,IDirect3DTexture9**);
platform3g::DeviceResult CreateStreamedCanvas(std::shared_ptr<Session>,std::uint32_t width,std::uint32_t height,IDirect3DTexture9**);
void RefreshCanvas(void*,std::span<const std::byte>,int pitch);
platform3g::DeviceResult Create(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,IDirect3DTexture9**);
platform3g::DeviceResult Decode(const void*,std::size_t,std::uint32_t,std::uint32_t,std::uint32_t,IDirect3DTexture9**);
platform3g::DeviceResult Decode(std::shared_ptr<Session>,const void*,std::size_t,std::uint32_t,std::uint32_t,std::uint32_t,IDirect3DTexture9**);
platform3g::DeviceResult DecodeBitmap(const void*,std::size_t,std::uint32_t,IDirect3DTexture9**);
platform3g::DeviceResult DecodeBitmap(std::shared_ptr<Session>,const void*,std::size_t,std::uint32_t,IDirect3DTexture9**);
void Update(void*,void*);
}
