// SPDX-License-Identifier: GPL-2.0-or-later
#include "campaign_planet_compute.hpp"
#include "campaign_planet_shader.hpp"
#include <cstring>
#include <stdexcept>
namespace srhd_awa::matrixgame {
namespace {
constexpr std::uint32_t CommandBytes=DK_MEMBLOCK_ALIGNMENT*16;
std::uint32_t Align(std::size_t size){
    if(size>UINT32_MAX-(DK_MEMBLOCK_ALIGNMENT-1))throw std::length_error("planet compute allocation");
    return (std::uint32_t(size)+DK_MEMBLOCK_ALIGNMENT-1)&~(DK_MEMBLOCK_ALIGNMENT-1);
}
}
CampaignPlanetCompute::CampaignPlanetCompute(dk::Device device):device_(device){
    code_=dk::MemBlockMaker{device_,Align(campaign_planet_compiled::shader.size()+DK_SHADER_CODE_UNUSABLE_SIZE)}
        .setFlags(DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached|DkMemBlockFlags_Code).create();
    command_memory_=dk::MemBlockMaker{device_,CommandBytes}.setFlags(DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached).create();
    if(!code_ || !command_memory_)throw std::bad_alloc();
    std::memcpy(code_.getCpuAddr(),campaign_planet_compiled::shader.data(),campaign_planet_compiled::shader.size());
    dk::ShaderMaker{code_,0}.initialize(shader_);
    if(!dkShaderIsValid(&shader_) || shader_.getStage()!=DkStage_Compute)throw std::runtime_error("invalid planet compute shader");
    commands_=dk::CmdBufMaker{device_}.create();
    queue_=dk::QueueMaker{device_}.setFlags(DkQueueFlags_Compute).create();
    if(!commands_ || !queue_)throw std::runtime_error("planet compute queue unavailable");
}
void CampaignPlanetCompute::Reserve(dk::UniqueMemBlock& memory,std::uint32_t& capacity,std::size_t bytes,std::uint32_t flags){
    if(bytes<=capacity && memory)return;
    const auto size=Align(bytes);
    auto next=dk::MemBlockMaker{device_,size}.setFlags(flags).create();
    if(!next)throw std::bad_alloc();memory=std::move(next);capacity=size;
}
void CampaignPlanetCompute::Dispatch(std::span<const std::uint32_t> input,std::span<std::uint32_t> output,unsigned pairs,unsigned height){
    if(!pairs || !height || input.empty() || output.size()!=std::size_t(pairs)*height || queue_.isInErrorState())throw std::runtime_error("planet compute dispatch unavailable");
    Reserve(input_,input_capacity_,input.size_bytes(),DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached);
    Reserve(output_,output_capacity_,output.size_bytes(),DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuUncached);
    std::memcpy(input_.getCpuAddr(),input.data(),input.size_bytes());
    std::memcpy(output_.getCpuAddr(),output.data(),output.size_bytes());
    commands_.clear();commands_.addMemory(command_memory_,0,CommandBytes);
    commands_.barrier(DkBarrier_Full,DkInvalidateFlags_L2Cache|DkInvalidateFlags_Shader);
    commands_.bindShaders(DkStageFlag_Compute,{&shader_});
    commands_.bindStorageBuffer(DkStage_Compute,0,input_.getGpuAddr(),std::uint32_t(input.size_bytes()));
    commands_.bindStorageBuffer(DkStage_Compute,1,output_.getGpuAddr(),std::uint32_t(output.size_bytes()));
    commands_.dispatchCompute((pairs+7)/8,(height+7)/8,1);
    commands_.barrier(DkBarrier_Full,DkInvalidateFlags_L2Cache);
    queue_.submitCommands(commands_.finishList());queue_.flush();queue_.waitIdle();
    if(queue_.isInErrorState())throw std::runtime_error("planet compute queue failed");
    std::memcpy(output.data(),output_.getCpuAddr(),output.size_bytes());
}
}
