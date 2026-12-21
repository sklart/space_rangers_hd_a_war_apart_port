// SPDX-License-Identifier: GPL-2.0-or-later
#include "campaign_compute.hpp"
#include "campaign_planet_shader.hpp"
#include "campaign_alpha_shader.hpp"
#include <cstring>
#include <stdexcept>
namespace srhd_awa::matrixgame {
namespace {
constexpr std::uint32_t CommandBytes=DK_MEMBLOCK_ALIGNMENT*16;
std::uint32_t Align(std::size_t size){
    if(size>UINT32_MAX-(DK_MEMBLOCK_ALIGNMENT-1))throw std::length_error("campaign compute allocation");
    return (std::uint32_t(size)+DK_MEMBLOCK_ALIGNMENT-1)&~(DK_MEMBLOCK_ALIGNMENT-1);
}
}
CampaignCompute::CampaignCompute(dk::Device device):device_(device){
    command_memory_=dk::MemBlockMaker{device_,CommandBytes}.setFlags(DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached).create();
    if(!command_memory_)throw std::bad_alloc();
    commands_=dk::CmdBufMaker{device_}.create();
    queue_=dk::QueueMaker{device_}.setFlags(DkQueueFlags_Compute).create();
    if(!commands_ || !queue_)throw std::runtime_error("campaign compute queue unavailable");
}
dk::Shader& CampaignCompute::Shader(CampaignComputeProgram program){
    auto& selected=program==CampaignComputeProgram::Planet?planet_:alpha_;
    if(!selected.code){
        const auto bytes=program==CampaignComputeProgram::Planet
            ?std::span<const std::uint8_t>(campaign_planet_compiled::shader)
            :std::span<const std::uint8_t>(campaign_alpha_compiled::shader);
        auto code=dk::MemBlockMaker{device_,Align(bytes.size()+DK_SHADER_CODE_UNUSABLE_SIZE)}
            .setFlags(DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached|DkMemBlockFlags_Code).create();
        if(!code)throw std::bad_alloc();
        std::memcpy(code.getCpuAddr(),bytes.data(),bytes.size());
        dk::ShaderMaker{code,0}.initialize(selected.shader);
        if(!dkShaderIsValid(&selected.shader) || selected.shader.getStage()!=DkStage_Compute)throw std::runtime_error("invalid campaign compute shader");
        selected.code=std::move(code);
    }
    return selected.shader;
}
void CampaignCompute::Reserve(dk::UniqueMemBlock& memory,std::uint32_t& capacity,std::size_t bytes,std::uint32_t flags){
    if(bytes<=capacity && memory)return;
    const auto size=Align(bytes);
    auto next=dk::MemBlockMaker{device_,size}.setFlags(flags).create();
    if(!next)throw std::bad_alloc();memory=std::move(next);capacity=size;
}
void CampaignCompute::Dispatch(CampaignComputeProgram program,std::span<const std::uint32_t> input,std::span<std::uint32_t> output,unsigned pairs,unsigned height){
    if(!pairs || !height || input.empty() || output.size()!=std::size_t(pairs)*height || queue_.isInErrorState())throw std::runtime_error("campaign compute dispatch unavailable");
    Reserve(input_,input_capacity_,input.size_bytes(),DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached);
    Reserve(output_,output_capacity_,output.size_bytes(),DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuUncached);
    std::memcpy(input_.getCpuAddr(),input.data(),input.size_bytes());
    std::memcpy(output_.getCpuAddr(),output.data(),output.size_bytes());
    commands_.clear();commands_.addMemory(command_memory_,0,CommandBytes);
    commands_.barrier(DkBarrier_Full,DkInvalidateFlags_L2Cache|DkInvalidateFlags_Shader);
    commands_.bindShaders(DkStageFlag_Compute,{&Shader(program)});
    commands_.bindStorageBuffer(DkStage_Compute,0,input_.getGpuAddr(),std::uint32_t(input.size_bytes()));
    commands_.bindStorageBuffer(DkStage_Compute,1,output_.getGpuAddr(),std::uint32_t(output.size_bytes()));
    commands_.dispatchCompute((pairs+7)/8,(height+7)/8,1);
    commands_.barrier(DkBarrier_Full,DkInvalidateFlags_L2Cache);
    queue_.submitCommands(commands_.finishList());queue_.flush();queue_.waitIdle();
    if(queue_.isInErrorState())throw std::runtime_error("campaign compute queue failed");
    std::memcpy(output.data(),output_.getCpuAddr(),output.size_bytes());
}
}
