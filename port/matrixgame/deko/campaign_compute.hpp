// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <deko3d.hpp>
#include <cstddef>
#include <cstdint>
#include <span>
#include <array>
#include "../native-engine/campaign_frame_layout.hpp"
namespace srhd_awa::matrixgame {
class CampaignCompute {
public:
    explicit CampaignCompute(dk::Device device);
    std::span<std::uint32_t> PrepareInput(std::size_t words);
    std::span<std::uint32_t> PrepareOutput(std::size_t words);
    void Dispatch(CampaignComputeProgram program,std::span<const std::uint32_t> input,unsigned pairs,unsigned height);
    void* AllocateFrame(const void* owner,int width,int height,int pitch);
    bool ReleaseFrame(const void* owner,const void* pixels) noexcept;
    bool MatchesFrame(const void* pixels,int width,int height,int pitch) noexcept;
    DkGpuAddr FrameSource(const void* pixels,int width,int height,int pitch);
    void DispatchFrame(CampaignComputeProgram program,std::span<const std::uint32_t> input,
                       const void* pixels,int width,int height,const CampaignFrameLayout& layout);
private:
    dk::Shader& Shader(CampaignComputeProgram program);
    void Reserve(dk::UniqueMemBlock& memory,std::uint32_t& capacity,std::size_t bytes,std::uint32_t flags);
    void DispatchBuffer(CampaignComputeProgram program,std::span<const std::uint32_t> input,unsigned pairs,unsigned height,DkGpuAddr output,std::uint32_t output_bytes);
    dk::Device device_;
    struct Program {dk::UniqueMemBlock code;dk::Shader shader;};
    Program planet_,alpha_,sprite_;
    struct Frame {
        dk::UniqueMemBlock memory;
        const void* owner{};
        int width{},height{},pitch{};
        std::uint32_t capacity{};
    };
    Frame* FindFrame(const void* pixels,int width,int height,int pitch) noexcept;
    std::array<Frame,8> frames_;
    dk::UniqueMemBlock command_memory_,input_,output_;
    dk::UniqueCmdBuf commands_;
    dk::UniqueQueue queue_;
    std::uint32_t input_capacity_{},output_capacity_{};
    std::size_t input_words_{},output_words_{};
};
}
