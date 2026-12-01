// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "platform_3g.hpp"
#include "native_texture.hpp"
#include "buffer_resources.hpp"
#include "native_state_layout.hpp"
#include "../deko/fixed_vertex.hpp"
#include "../deko/pixel_fog.hpp"
#include "../deko/stencil_state.hpp"
#include <map>
#include <optional>
namespace srhd_awa::matrixgame::platform3g {
// All mutable state consumed by DekoDevice::Record. Shader programs and owned
// presentation targets have a separate restore lease; acquire/submit is not snapshot state.
struct PreparedDrawState {
    materials::PixelFogUniforms fog;
    MeshStencilState stencil;
    materials::Uniforms combiner;
    std::uint32_t fill_mode{};
};
// Game setters address a fixed set of registers. Keep a map-compatible
// view only for diagnostics that inspect or mutate raw state directly.
class NativeRenderRegisters {
    friend struct NativeRenderState;
    using Map=std::map<std::uint32_t,std::uint32_t>;
    std::array<std::uint32_t,NativeRenderWords.size()> words_;
    std::uint32_t rejected_draw_words_{};
    mutable std::optional<Map> diagnostic_;
    mutable std::optional<MeshStencilState> prepared_stencil_;
    struct PreparedFog {std::array<float,4> projection;materials::PixelFogUniforms values;};
    mutable std::optional<PreparedFog> prepared_fog_;
    Map& Diagnostic()const;
    void Set(std::uint32_t id,std::uint32_t value);
public:
    NativeRenderRegisters()noexcept;
    bool Canonical()const noexcept{return !diagnostic_;}
    std::uint32_t at(std::uint32_t id)const;
    std::uint32_t& at(std::uint32_t id){return Diagnostic().at(id);}
    std::uint32_t& operator[](std::uint32_t id){return Diagnostic()[id];}
    std::size_t size()const noexcept{return diagnostic_?diagnostic_->size():words_.size();}
    void erase(std::uint32_t id){Diagnostic().erase(id);}
    void clear(){Diagnostic().clear();}
    void emplace(std::uint32_t id,std::uint32_t value){Diagnostic().emplace(id,value);}
    auto begin()const{return Diagnostic().cbegin();}
    auto end()const{return Diagnostic().cend();}
    auto rbegin()const{return Diagnostic().crbegin();}
};
struct NativeRenderState {
    materials::Combiner combiner;
    materials::FixedVertexState vertex;
    std::array<std::shared_ptr<native_texture::Texture>,8> textures;
    std::array<MeshSamplerState,8> samplers;
    MeshRasterState raster;
    std::uint32_t cull{3},shade{2};
    NativeRenderRegisters registers;
    void Render(std::uint32_t,std::uint32_t,bool retain_prepared_combiner=false);
    std::uint32_t Render(std::uint32_t)const;
    void Sampler(std::uint32_t,std::uint32_t,std::uint32_t);
    std::uint32_t Sampler(std::uint32_t,std::uint32_t)const;
    const auto& SamplerExtra()const noexcept{return sampler_extra_;}
    void ValidateDraw(bool points=false,bool lines=false,std::uint32_t samples=0,std::uint32_t quality=0)const;
    PreparedDrawState PrepareDraw(bool points=false,bool lines=false,std::uint32_t samples=0,std::uint32_t quality=0,
        bool optimize=false,bool cached_draw_rules=false,bool cached_sampler_rules=false,bool prepare_fill_mode=false,
        bool cache_fog=false)const;
    void ValidateClear()const;
    materials::PixelFogUniforms PixelFog()const;
    MeshStencilState Stencil()const;
private:
    // BORDERCOLOR, MAXMIPLEVEL, SRGBTEXTURE, ELEMENTINDEX, DMAPOFFSET.
    std::array<std::array<std::uint32_t,5>,8> sampler_extra_{};
    unsigned unsupported_sampler_slots_{};
};
class NativeStateStore {
public:
    NativeStateStore();
    ~NativeStateStore();
    NativeStateStore(const NativeStateStore&)=delete;
    const NativeRenderState& Read()const;
    NativeRenderState& Edit();
    std::unique_ptr<DeviceStateLease> Capture();
    void ResetPrepared(std::shared_ptr<NativeRenderState>,bool clear_bindings=true)noexcept;
    std::size_t Outstanding()const noexcept;
    void AddDeviceTextureReferences(native_texture::DeviceReferences&)const noexcept;
    void Frame(bool)noexcept;
    void Close()noexcept;
private:
    struct Control;
    struct Lease;
    std::shared_ptr<Control> control_;
};
}
