// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <deko3d.hpp>
#include <cstddef>
#include <cstdint>
#include <span>
namespace srhd_awa::matrixgame {
class CampaignPlanetCompute {
public:
    explicit CampaignPlanetCompute(dk::Device device);
    void Dispatch(std::span<const std::uint32_t> input,std::span<std::uint32_t> output,unsigned pairs,unsigned height);
private:
    void Reserve(dk::UniqueMemBlock& memory,std::uint32_t& capacity,std::size_t bytes,std::uint32_t flags);
    dk::Device device_;
    dk::UniqueMemBlock code_,command_memory_,input_,output_;
    dk::Shader shader_;
    dk::UniqueCmdBuf commands_;
    dk::UniqueQueue queue_;
    std::uint32_t input_capacity_{},output_capacity_{};
};
}
