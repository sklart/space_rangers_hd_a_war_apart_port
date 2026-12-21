// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <deko3d.hpp>
#include <cstddef>
#include <cstdint>
#include <span>
namespace srhd_awa::matrixgame {
enum class CampaignComputeProgram { Planet, Alpha };
class CampaignCompute {
public:
    explicit CampaignCompute(dk::Device device);
    void Dispatch(CampaignComputeProgram program,std::span<const std::uint32_t> input,std::span<std::uint32_t> output,unsigned pairs,unsigned height);
private:
    dk::Shader& Shader(CampaignComputeProgram program);
    void Reserve(dk::UniqueMemBlock& memory,std::uint32_t& capacity,std::size_t bytes,std::uint32_t flags);
    dk::Device device_;
    struct Program {dk::UniqueMemBlock code;dk::Shader shader;};
    Program planet_,alpha_;
    dk::UniqueMemBlock command_memory_,input_,output_;
    dk::UniqueCmdBuf commands_;
    dk::UniqueQueue queue_;
    std::uint32_t input_capacity_{},output_capacity_{};
};
}
