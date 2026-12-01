// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include "../deko/stencil_state.hpp"
namespace srhd_awa::matrixgame::platform3g {
// Only state emitted by the original draw path belongs here. Invalidate when
// command recording is restarted or another renderer changes these bindings.
class NativeCommandStateCache {
public:
    using ColorKey=std::array<std::uint32_t,11>;
    enum ColorCommand : unsigned {ColorState=1,ColorWrite=2,BlendState=4,AlphaRef=8,AllColorCommands=15};
    struct DepthKey {
        bool depth_test{},depth_write{};std::uint32_t depth_compare{};MeshStencilState stencil;
        bool operator==(const DepthKey&)const=default;
    };
private:
    bool multisample_{},material_bindings_{},line_state_{};
    std::optional<unsigned> vertex_layout_;
    std::optional<std::array<float,4>> viewport_;
    std::optional<std::array<unsigned,4>> scissor_;
    std::optional<std::array<std::uint32_t,2>> raster_;
    std::optional<ColorKey> color_;
    std::optional<DepthKey> depth_;
    std::optional<std::uint32_t> stencil_masks_;
    std::optional<std::uint64_t> sampler_set_,fragment_uniforms_,vertex_uniforms_;
    std::optional<std::array<std::uint64_t,2>> image_set_;
    std::optional<std::array<std::uint64_t,2>> vertex_buffer_,index_buffer_;
public:
    void Invalidate() noexcept {
        multisample_=material_bindings_=line_state_=false;vertex_layout_.reset();
        viewport_.reset();scissor_.reset();raster_.reset();color_.reset();depth_.reset();
        stencil_masks_.reset();
        sampler_set_.reset();image_set_.reset();fragment_uniforms_.reset();vertex_uniforms_.reset();
        vertex_buffer_.reset();index_buffer_.reset();
    }
    bool NeedsVertexLayout(unsigned packed_stride=0) const noexcept {return vertex_layout_!=packed_stride;}
    void VertexLayoutBound(unsigned packed_stride=0) noexcept {vertex_layout_=packed_stride;}
    bool NeedsMultisample() const noexcept {return !multisample_;}
    void MultisampleBound() noexcept {multisample_=true;}
    bool NeedsMaterialBindings() const noexcept {return !material_bindings_;}
    void MaterialBindingsBound() noexcept {material_bindings_=true;}
    bool NeedsLineState()const noexcept{return !line_state_;}
    void LineStateBound()noexcept{line_state_=true;}
    bool NeedsViewport(const std::array<float,4>& v) const noexcept {return !viewport_ || *viewport_!=v;}
    void ViewportBound(const std::array<float,4>& v) noexcept {viewport_=v;}
    bool NeedsScissor(const std::array<unsigned,4>& v) const noexcept {return !scissor_ || *scissor_!=v;}
    void ScissorBound(const std::array<unsigned,4>& v) noexcept {scissor_=v;}
    void InvalidateScissor() noexcept {scissor_.reset();}
    bool NeedsRaster(const std::array<std::uint32_t,2>& v)const noexcept{return !raster_ || *raster_!=v;}
    void RasterBound(const std::array<std::uint32_t,2>& v)noexcept{raster_=v;}
    bool NeedsColor(const ColorKey& v)const noexcept{return !color_ || *color_!=v;}
    // Keys use MeshRasterState::Words order. Match the arguments emitted by
    // each deko3d call, including the forced ALWAYS when alpha test is off.
    unsigned ColorChanges(const ColorKey& v)const noexcept{
        if(!color_)return AllColorCommands;
        const auto& old=*color_;
        const auto alpha_compare=[](const ColorKey& key){return key[2]?key[7]:8u;};
        return (old[8]!=v[8] || alpha_compare(old)!=alpha_compare(v)?ColorState:0u) |
            (old[9]!=v[9]?ColorWrite:0u) |
            (old[3]!=v[3] || old[4]!=v[4] || old[10]!=v[10]?BlendState:0u) |
            (old[6]!=v[6]?AlphaRef:0u);
    }
    void ColorBound(const ColorKey& v)noexcept{color_=v;}
    bool NeedsDepth(const DepthKey& v)const noexcept{return !depth_ || *depth_!=v;}
    void DepthBound(const DepthKey& v)noexcept{depth_=v;}
    bool NeedsStencilMasks(std::uint32_t key)const noexcept{return stencil_masks_!=key;}
    void StencilMasksBound(std::uint32_t key)noexcept{stencil_masks_=key;}
    bool NeedsSamplerSet(std::uint64_t address)const noexcept{return !sampler_set_ || *sampler_set_!=address;}
    void SamplerSetBound(std::uint64_t address)noexcept{sampler_set_=address;}
    bool NeedsImageSet(std::uint64_t address,unsigned slots=8)const noexcept{
        return image_set_!=std::array<std::uint64_t,2>{address,slots};
    }
    void ImageSetBound(std::uint64_t address,unsigned slots=8)noexcept{image_set_=std::array<std::uint64_t,2>{address,slots};}
    bool NeedsFragmentUniforms(std::uint64_t address)const noexcept{return !fragment_uniforms_ || *fragment_uniforms_!=address;}
    void FragmentUniformsBound(std::uint64_t address)noexcept{fragment_uniforms_=address;}
    bool NeedsVertexUniforms(std::uint64_t address)const noexcept{return vertex_uniforms_!=address;}
    void VertexUniformsBound(std::uint64_t address)noexcept{vertex_uniforms_=address;}
    bool NeedsVertexBuffer(std::uint64_t address,std::uint64_t size)const noexcept{
        return vertex_buffer_!=std::array{address,size};
    }
    void VertexBufferBound(std::uint64_t address,std::uint64_t size)noexcept{vertex_buffer_=std::array{address,size};}
    bool NeedsIndexBuffer(std::uint64_t address,std::uint64_t format)const noexcept{
        return index_buffer_!=std::array{address,format};
    }
    void IndexBufferBound(std::uint64_t address,std::uint64_t format)noexcept{index_buffer_=std::array{address,format};}
};
}
