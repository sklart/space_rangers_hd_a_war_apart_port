// SPDX-License-Identifier: GPL-2.0-or-later
#include "native_texture.hpp"
#include "texture_asset.hpp"
#include "unmanaged_bitmap_filter.hpp"
#include <algorithm>
#include <bit>
#include <cstring>
#include <map>
namespace srhd_awa::matrixgame::native_texture {
namespace p=platform3g;
namespace {
std::map<void*,std::shared_ptr<Texture>> handles;
struct Format {unsigned bytes,block;};
Format Layout(std::uint32_t f){switch(f){
case 21:case 22:return {4,1}; // A8R8G8B8/X8R8G8B8
case 23:case 24:case 25:case 26:return {2,1}; // 565/X1555/1555/4444
case 28:case 50:return {1,1}; // A8/L8
case 51:return {2,1}; // A8L8
case 0x31545844:return {8,4};case 0x33545844:case 0x35545844:return {16,4};
default:throw p::Unsupported("native texture pixel format");}}
void Live(const Texture& t){if(!t.session || !t.session->upload)throw p::Unsupported("native texture device lifetime ended");}
std::shared_ptr<Session> Active(){auto* provider=dynamic_cast<Provider*>(&p::ReadyDevice());if(!provider)throw p::Unsupported("native texture provider unavailable");return provider->TextureSession();}
}
std::size_t HandleCount()noexcept{return handles.size();}
std::shared_ptr<Texture> Find(void* token){auto it=handles.find(token);if(it==handles.end())throw std::invalid_argument("unregistered native texture token");return it->second;}
void ValidateUpload(const Texture& t,bool external_canvas){
    if(t.levels.empty())throw std::invalid_argument("empty native texture upload");
    if(external_canvas!=t.external_canvas_pixels || (external_canvas &&
       (!t.streaming_canvas || t.levels.size()!=1 || t.format!=23 || t.pool!=1 || t.usage)))
        throw std::invalid_argument("native canvas upload source");
    auto w=t.levels.front().width,h=t.levels.front().height;const auto f=Layout(t.format);
    if(!w || !h || w>8192 || h>8192 || t.levels.size()>std::bit_width(std::max(w,h)))throw std::invalid_argument("native upload extent/count");
    std::size_t total=0;
    for(const auto& l:t.levels){const auto pitch=((w+f.block-1)/f.block)*f.bytes,rows=(h+f.block-1)/f.block;
        const auto size=std::size_t(pitch)*rows;
        if(l.width!=w || l.height!=h || l.pitch!=pitch || l.rows!=rows ||
           l.bytes.size()!=(external_canvas?0:size) || l.locked)
            throw std::invalid_argument("native upload mip layout");
        if(size>64*1024*1024-total)throw std::length_error("native upload byte limit");total+=size;w=std::max(1u,w/2);h=std::max(1u,h/2);
    }
}
void Session::Invalidate()noexcept {for(auto& w:textures)if(auto t=w.lock())t->image.reset();}
void Session::Shutdown()noexcept {upload={};upload_canvas={};Invalidate();textures.clear();}
bool Session::EvictManaged(const Texture* exclude){
    std::shared_ptr<Texture> victim;
    for(auto& weak:textures){
        auto candidate=weak.lock();
        if(!candidate || candidate.get()==exclude || candidate->pool!=1 || candidate->usage ||
           !candidate->image || candidate->image.use_count()!=1)continue;
        if(std::any_of(candidate->levels.begin(),candidate->levels.end(),[](const Level& l){return l.locked;}))continue;
        if(!victim || candidate->priority<victim->priority ||
           (candidate->priority==victim->priority && candidate->last_use<victim->last_use))victim=std::move(candidate);
    }
    if(!victim)return false;
    victim->image.reset();++managed_evictions;return true;
}
namespace {
template<class Upload>
std::shared_ptr<Image> UploadResident(const Texture& texture,const Texture* exclude,Upload upload){
    for(;;){
        try{return upload();}
        catch(const ResidencyExhausted&){
            // Only actual arena exhaustion permits eviction/retry. General CPU
            // OOM, decoder and GPU/queue failures retain their original failure.
            if(!texture.session->EvictManaged(exclude))throw;
        }
    }
}
}
void RefreshCanvas(void* token,std::span<const std::byte> rows,int pitch){
    auto texture=Find(token);
    Live(*texture);
    if(!texture->external_canvas_pixels || !texture->session->upload_canvas)
        throw p::Unsupported("native streamed canvas upload unavailable");
    auto next=UploadResident(*texture,texture.get(),[&]{
        return texture->session->upload_canvas(*texture,rows,pitch);
    });
    if(!next)throw std::runtime_error("native streamed canvas upload returned no image");
    texture->image=std::move(next);
    texture->dirty=false;
}
void Release(void* token)noexcept {if(!token)return;auto it=handles.find(token);if(it==handles.end())std::terminate();handles.erase(it);}
std::shared_ptr<Image> Resident(const std::shared_ptr<Texture>& t,bool use_lock_summary){
    if(!t)throw std::invalid_argument("null native texture");Live(*t);
    if(t->pool==2)throw p::Unsupported("system memory texture cannot be sampled");
    const bool locked=use_lock_summary?t->HasLockedLevels():
        std::any_of(t->levels.begin(),t->levels.end(),[](const Level& l){return l.locked;});
    if(locked)throw std::logic_error("native texture still locked");
    if((t->usage&1u) && t->render_initialized && (t->dirty || !t->image))throw p::Unsupported("render texture contents require original recreation/restore");
    if(t->dirty || !t->image){
        if(t->external_canvas_pixels)throw p::Unsupported("native streamed canvas needs fresh pixels");
        ValidateUpload(*t);auto next=UploadResident(*t,t.get(),[&]{return t->session->upload(*t);});
        if(!next)throw std::runtime_error("native texture upload returned no image");
        t->image=std::move(next);t->dirty=false;if(t->usage&1u)t->render_initialized=true;
    }
    t->last_use=++t->session->residency_clock;
    return t->image;
}
void Preload(void* token){(void)Resident(Find(token));}
std::uint32_t Priority(void* token,std::uint32_t value){auto t=Find(token);auto old=t->priority;t->priority=value;return old;}
std::uint32_t Levels(void* token){return std::uint32_t(Find(token)->levels.size());}
p::DeviceResult Describe(void* token,std::uint32_t level,legacy_texture::LevelDesc* out){if(!out)throw std::invalid_argument("null native texture desc");auto t=Find(token);auto& l=t->levels.at(level);*out={l.width,l.height,t->format};return 0;}
p::DeviceResult Lock(void* token,std::uint32_t level,legacy_texture::LockedRect* out,const legacy_texture::TextureRect* region,std::uint32_t flags){
    if(!out || (flags&~(16u|2048u|8192u|32768u)))throw p::Unsupported("native texture lock flags");
    auto t=Find(token);Live(*t);if(t->external_canvas_pixels || (t->usage&1u))throw p::Unsupported("texture has no lockable CPU pixels");auto& l=t->levels.at(level);if(l.locked)throw std::logic_error("native texture double lock");
    const auto f=Layout(t->format);std::uint32_t x=0,y=0;
    if(region){if(region->left<0 || region->top<0 || region->right<=region->left || region->bottom<=region->top ||
        std::uint32_t(region->right)>l.width || std::uint32_t(region->bottom)>l.height)throw std::out_of_range("native texture lock rect");
        x=region->left;y=region->top;
        if(f.block>1 && (x%4 || y%4 || (std::uint32_t(region->right)!=l.width && region->right%4) || (std::uint32_t(region->bottom)!=l.height && region->bottom%4)))throw std::invalid_argument("compressed texture lock alignment");}
    if(flags&32768u)throw p::Unsupported("native texture NO_DIRTY_UPDATE lock");
    if((flags&8192u) && (!(t->usage&512u) || region || (flags&16u)))throw std::invalid_argument("native texture DISCARD lock");
    t->SetLevelLocked(level,true);l.read_only=flags&16u;*out={int(l.pitch),l.bytes.data()+std::size_t(y/f.block)*l.pitch+(x/f.block)*f.bytes};return 0;
}
p::DeviceResult Unlock(void* token,std::uint32_t level){auto t=Find(token);auto& l=t->levels.at(level);if(!l.locked)throw std::logic_error("native texture unlock without lock");t->SetLevelLocked(level,false);if(!l.read_only)t->dirty=true;return 0;}
namespace {
p::DeviceResult CreateTexture(std::shared_ptr<Session> session,std::uint32_t w,std::uint32_t h,std::uint32_t levels,std::uint32_t usage,std::uint32_t format,std::uint32_t pool,IDirect3DTexture9** out,bool streaming_canvas,bool external_canvas=false){
    if(!out)throw std::invalid_argument("null native texture output");*out=nullptr;
    if(!w || !h || w>8192 || h>8192 || pool>2)throw std::invalid_argument("native texture create extent/pool");
    if(usage&~513u)throw p::Unsupported("native depth/autogen texture creation not connected");
    if((usage&1u) && (usage!=1 || pool!=0 || levels!=1 || (format!=21 && format!=22 && format!=28)))throw p::Unsupported("native render texture format/mips/pool/usage");
    if(usage && pool==1)throw std::invalid_argument("dynamic managed texture");
    const auto f=Layout(format);const auto full=std::bit_width(std::max(w,h));if(!levels)levels=full;if(levels>full)throw std::invalid_argument("native texture mip count");
    auto t=std::make_shared<Texture>();t->session=std::move(session);Live(*t);t->format=format;t->pool=pool;t->usage=usage;
    t->streaming_canvas=streaming_canvas;
    t->external_canvas_pixels=external_canvas;
    std::size_t bytes=0;for(unsigned i=0;i<levels;++i){const auto pitch=((w+f.block-1)/f.block)*f.bytes,rows=(h+f.block-1)/f.block;
        if(std::uint64_t(pitch)*rows>64*1024*1024-bytes)throw std::length_error("native texture CPU byte limit");
        t->levels.push_back({w,h,pitch,rows,std::vector<std::byte>(external_canvas?0:std::size_t(pitch)*rows)});bytes+=std::size_t(pitch)*rows;w=std::max(1u,w/2);h=std::max(1u,h/2);}
    // The canvas supplies every pixel before its first draw.
    if(pool!=2 && !streaming_canvas)(void)Resident(t);
    t->session->textures.push_back(t);auto* key=t.get();handles.emplace(key,std::move(t));*out=reinterpret_cast<IDirect3DTexture9*>(key);return 0;
}
}
p::DeviceResult Create(std::shared_ptr<Session> session,std::uint32_t w,std::uint32_t h,std::uint32_t levels,std::uint32_t usage,std::uint32_t format,std::uint32_t pool,IDirect3DTexture9** out){
    return CreateTexture(std::move(session),w,h,levels,usage,format,pool,out,false);
}
p::DeviceResult CreateCanvas(std::shared_ptr<Session> session,std::uint32_t w,std::uint32_t h,IDirect3DTexture9** out){
    return CreateTexture(std::move(session),w,h,1,0,23,1,out,true);
}
p::DeviceResult CreateStreamedCanvas(std::shared_ptr<Session> session,std::uint32_t w,std::uint32_t h,IDirect3DTexture9** out){
    return CreateTexture(std::move(session),w,h,1,0,23,1,out,true,true);
}
p::DeviceResult Create(std::uint32_t w,std::uint32_t h,std::uint32_t levels,std::uint32_t usage,std::uint32_t format,std::uint32_t pool,IDirect3DTexture9** out){return Create(Active(),w,h,levels,usage,format,pool,out);}
namespace {
// The format is selected once per level so the pixel loop has a fixed stride.
template<unsigned format>
void ConvertRgbaLevel(const TextureLevel& source, Level& target) {
    constexpr unsigned pixel_bytes = format == 21 || format == 22 ? 4 : 2;
    for (unsigned y = 0; y < source.height; ++y) {
        const auto* input = source.bytes.data() + std::size_t(y) * source.pitch;
        auto* output = target.bytes.data() + std::size_t(y) * target.pitch;
        for (unsigned x = 0; x < source.width; ++x, input += 4, output += pixel_bytes) {
            if constexpr (format == 21 || format == 22) {
                output[0] = input[2];
                output[1] = input[1];
                output[2] = input[0];
                output[3] = format == 22 ? std::byte{255} : input[3];
            } else {
                const auto r = unsigned(input[0]), g = unsigned(input[1]);
                const auto b = unsigned(input[2]), a = unsigned(input[3]);
                std::uint16_t value;
                if constexpr (format == 23) {
                    value = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
                } else if constexpr (format == 25) {
                    value = ((a >> 7) << 15) | ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
                } else {
                    static_assert(format == 26);
                    value = ((a >> 4) << 12) | ((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4);
                }
                std::memcpy(output, &value, sizeof(value));
            }
        }
    }
}

p::DeviceResult Publish(std::shared_ptr<Session> session,TextureAsset asset,std::uint32_t format,std::uint32_t pool,IDirect3DTexture9** out){
    std::uint32_t natural=asset.format==TextureFormat::RGBA8?21u:asset.format==TextureFormat::BC1?0x31545844u:asset.format==TextureFormat::BC2?0x33545844u:0x35545844u;
    if(!format)format=natural;
    if(format!=natural && (natural!=21 || (format!=22 && format!=23 && format!=25 && format!=26)))throw p::Unsupported("native texture formatted decode conversion");
    if(pool>2)throw p::Unsupported("native decoded texture pool");
    IDirect3DTexture9* candidate{};Create(std::move(session),asset.levels[0].width,asset.levels[0].height,std::uint32_t(asset.levels.size()),0,format,2,&candidate);
    struct Owner{IDirect3DTexture9* t;~Owner(){Release(t);}} owner{candidate};auto t=Find(candidate);
    for(unsigned i=0;i<asset.levels.size();++i){auto& src=asset.levels[i];auto& dst=t->levels[i];
        if(natural!=21){dst.bytes=src.bytes;continue;}
        switch (format) {
        case 21: ConvertRgbaLevel<21>(src, dst); break;
        case 22: ConvertRgbaLevel<22>(src, dst); break;
        case 23: ConvertRgbaLevel<23>(src, dst); break;
        case 25: ConvertRgbaLevel<25>(src, dst); break;
        case 26: ConvertRgbaLevel<26>(src, dst); break;
        default: throw p::Unsupported("native texture formatted decode conversion");
        }
    }
    t->pool=pool;t->dirty=true;
    if(pool!=2)(void)Resident(t); // Complete original payload before GPU publication.
    *out=candidate;owner.t=nullptr;return 0;
}
}
p::DeviceResult Decode(std::shared_ptr<Session> session,const void* input,std::size_t size,std::uint32_t levels,std::uint32_t format,std::uint32_t pool,IDirect3DTexture9** out){
    if(!out)throw std::invalid_argument("null native texture decode output");*out=nullptr;
    if(!input || !size)throw std::invalid_argument("native texture decode input");
    auto asset=TextureAsset::Decode({static_cast<const std::byte*>(input),size});
    if(format==0x31545844u && asset.format==TextureFormat::RGBA8){
        // Original formatted loader loads/encodes level zero with FILTER_NONE,
        // then generates BOX mips from the compressed previous level.
        asset.PrepareMips(TextureMipPolicy::OneLevel);asset.CompressBC1();
    }
    asset.PrepareMips(levels==1?TextureMipPolicy::OneLevel:TextureMipPolicy::CompleteBox,64*1024*1024,levels);
    return Publish(std::move(session),std::move(asset),format,pool,out);
}
p::DeviceResult DecodeBitmap(std::shared_ptr<Session> session,const void* input,std::size_t size,std::uint32_t levels,IDirect3DTexture9** out){
    if(!out || *out || !input || !size)throw std::invalid_argument("invalid native bitmap decode input/output");
    std::uint32_t format;auto asset=bitmap_filter::Decode({static_cast<const std::byte*>(input),size},format);
    asset.PrepareMips(levels==1?TextureMipPolicy::OneLevel:TextureMipPolicy::CompleteBox,64*1024*1024,levels);
    return Publish(std::move(session),std::move(asset),format,0,out);
}
p::DeviceResult DecodeBitmap(const void* b,std::size_t n,std::uint32_t l,IDirect3DTexture9** out){return DecodeBitmap(Active(),b,n,l,out);}
p::DeviceResult Decode(const void* b,std::size_t n,std::uint32_t l,std::uint32_t f,std::uint32_t pool,IDirect3DTexture9** out){return Decode(Active(),b,n,l,f,pool,out);}
void Update(void* source,void* destination){auto src=Find(source),dst=Find(destination);Live(*src);Live(*dst);
    if(src->session!=dst->session || src->pool!=2 || dst->pool!=0 || src->format!=dst->format || src->levels.size()!=dst->levels.size())throw p::Unsupported("native UpdateTexture resource compatibility");
    for(unsigned i=0;i<src->levels.size();++i)if(src->levels[i].locked || dst->levels[i].locked || src->levels[i].width!=dst->levels[i].width || src->levels[i].height!=dst->levels[i].height)throw std::invalid_argument("native UpdateTexture levels");
    auto next=*dst;for(unsigned i=0;i<src->levels.size();++i)next.levels[i].bytes=src->levels[i].bytes;next.dirty=true;
    auto ready=UploadResident(next,dst.get(),[&]{return next.session->upload(next);});
    if(!ready)throw std::runtime_error("native update returned no image");
    dst->levels.swap(next.levels);dst->image=std::move(ready);dst->dirty=false;
}
}
