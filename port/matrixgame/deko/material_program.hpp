// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "material_combiner.hpp"
#include "fixed_vertex.hpp"
#include "pixel_fog.hpp"
#include "material_uniform_packet.hpp"
#include <deko3d.hpp>
#include <memory>
#include <span>

namespace srhd_awa::matrixgame::materials {
// Texture cascade and optional original fixed vertex lighting/TCI program.
// Raster state, texture owners and frame lifecycle belong to the renderer.
// Shader validity does not by itself prove full native Init or a GPU frame.
class DekoCombinerProgram {
public:
    // Borrowed binding. The draw packet must retain its backing through queue completion.
    struct Binding {
        DkGpuAddr address{DK_GPU_ADDR_INVALID};
        bool has_vertex{};
        std::array<DkResHandle,8> textures{};
        DkGpuAddr previous_fragment{DK_GPU_ADDR_INVALID};
        DkGpuAddr FragmentAddress()const noexcept{return previous_fragment==DK_GPU_ADDR_INVALID?address:previous_fragment;}
        DkGpuAddr VertexAddress()const noexcept{
            return previous_fragment==DK_GPU_ADDR_INVALID?address+uniform_packet::VertexOffset:address;
        }
    };
    struct Packet {
        dk::UniqueMemBlock uniforms;
        bool has_vertex{};
        std::array<DkResHandle,8> textures;
    };
    DekoCombinerProgram(dk::Device,std::span<const std::byte> fragment_dksh,std::span<const std::byte> vertex_dksh={});
    bool VertexReady()const noexcept;
    Packet Prepare(const Combiner&,const std::array<DkResHandle,8>&,const VertexUniforms* vertex=nullptr,bool alpha_target=false,const PixelFogUniforms* fog=nullptr,std::uint32_t shade=2,dk::UniqueMemBlock completed_uniforms={})const;
    // Consumes the combiner value already validated by NativeRenderState::PrepareDraw
    // for this draw. Shader, shade, allocation and packet checks still run.
    Packet PrepareUniforms(Uniforms,const std::array<DkResHandle,8>&,const VertexUniforms*,bool,const PixelFogUniforms*,std::uint32_t,dk::UniqueMemBlock)const;
    // Packet, descriptor sets, textures and this program must outlive queue
    // completion; this does not steal another renderer's queue or submit it.
    void Bind(dk::CmdBuf,const Packet&)const;
    Binding PrepareUniformSlice(const Uniforms&,const std::array<DkResHandle,8>&,const VertexUniforms*,bool,
        const PixelFogUniforms*,std::uint32_t,std::span<std::byte>,DkGpuAddr)const;
    Binding PrepareUniformSlice(const uniform_packet::Fragment&,const std::array<DkResHandle,8>&,
        const VertexUniforms*,std::span<std::byte>,DkGpuAddr)const;
    Binding PrepareVertexSlice(const std::array<DkResHandle,8>&,const VertexUniforms&,
        std::span<std::byte>,DkGpuAddr vertex_address,DkGpuAddr fragment_address)const;
    void Bind(dk::CmdBuf,const Binding&,bool bind_fixed_state=true,bool bind_fragment_uniforms=true,
        bool bind_vertex_uniforms=true)const;
private:
    dk::Device device_;
    dk::UniqueMemBlock code_;
    dk::UniqueMemBlock vertex_code_;
    dk::Shader shader_;
    dk::Shader vertex_shader_;
};
}
