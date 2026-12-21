// SPDX-License-Identifier: GPL-2.0-or-later
#include "campaign_compute.hpp"
#include "campaign_planet_shader.hpp"
#include "campaign_alpha_shader.hpp"
#include "campaign_sprite_shader.hpp"
#include <cstring>
#include <stdexcept>
#include <switch.h>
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
    auto& selected=program==CampaignComputeProgram::Planet?planet_:program==CampaignComputeProgram::Alpha?alpha_:sprite_;
    if(!selected.code){
        const auto bytes=program==CampaignComputeProgram::Planet
            ?std::span<const std::uint8_t>(campaign_planet_compiled::shader)
            :program==CampaignComputeProgram::Alpha?std::span<const std::uint8_t>(campaign_alpha_compiled::shader)
            :std::span<const std::uint8_t>(campaign_sprite_compiled::shader);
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
std::span<std::uint32_t> CampaignCompute::PrepareInput(std::size_t words){
    input_words_=0;
    if(!words || words>UINT32_MAX/sizeof(std::uint32_t) || !queue_ || queue_.isInErrorState())throw std::runtime_error("campaign compute input unavailable");
    Reserve(input_,input_capacity_,words*sizeof(std::uint32_t),DkMemBlockFlags_CpuCached|DkMemBlockFlags_GpuCached);
    input_words_=words;
    return {static_cast<std::uint32_t*>(input_.getCpuAddr()),words};
}
std::span<std::uint32_t> CampaignCompute::PrepareOutput(std::size_t words){
    output_words_=0;
    if(!words || words>UINT32_MAX/sizeof(std::uint32_t) || !queue_ || queue_.isInErrorState())throw std::runtime_error("campaign compute output unavailable");
    Reserve(output_,output_capacity_,words*sizeof(std::uint32_t),DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuUncached);
    output_words_=words;
    return {static_cast<std::uint32_t*>(output_.getCpuAddr()),words};
}
void CampaignCompute::Dispatch(CampaignComputeProgram program,std::span<const std::uint32_t> input,unsigned pairs,unsigned height){
    if(output_words_!=std::size_t(pairs)*height || !output_)throw std::runtime_error("campaign compute output unavailable");
    const auto output_bytes=std::uint32_t(output_words_*sizeof(std::uint32_t));
    DispatchBuffer(program,input,pairs,height,output_.getGpuAddr(),output_bytes);
}
void CampaignCompute::DispatchBuffer(CampaignComputeProgram program,std::span<const std::uint32_t> input,unsigned pairs,unsigned height,DkGpuAddr output,std::uint32_t output_bytes){
    if(!pairs || !height || input.empty() || input.size()!=input_words_ || !input_ || input.data()!=input_.getCpuAddr() ||
       !queue_ || queue_.isInErrorState())throw std::runtime_error("campaign compute dispatch unavailable");
    input_words_=output_words_=0;
    // The CPU writes the packet through a cached mapping; publish it before
    // invalidating GPU caches and starting the compute pass.
    if(input_.flushCpuCache(0,std::uint32_t(input.size_bytes()))!=DkResult_Success)throw std::runtime_error("campaign compute input cache flush failed");
    commands_.clear();commands_.addMemory(command_memory_,0,CommandBytes);
    commands_.barrier(DkBarrier_Full,DkInvalidateFlags_L2Cache|DkInvalidateFlags_Shader);
    commands_.bindShaders(DkStageFlag_Compute,{&Shader(program)});
    commands_.bindStorageBuffer(DkStage_Compute,0,input_.getGpuAddr(),std::uint32_t(input.size_bytes()));
    commands_.bindStorageBuffer(DkStage_Compute,1,output,output_bytes);
    const bool row_owned=program==CampaignComputeProgram::Sprite && (input[9]&0x80000000u);
    commands_.dispatchCompute(row_owned?1:(pairs+7)/8,(height+7)/8,1);
    commands_.barrier(DkBarrier_Full,DkInvalidateFlags_L2Cache);
    queue_.submitCommands(commands_.finishList());queue_.flush();queue_.waitIdle();
    if(queue_.isInErrorState()){
        // Close the failed channel before the CPU restores any in-place pixels.
        queue_=nullptr;
        throw std::runtime_error("campaign compute queue failed");
    }
}
void* CampaignCompute::AllocateFrame(const void* owner,int width,int height,int pitch){
    if(!owner || width<=0 || height<=0 || width>8192 || height>8192 ||
       pitch!=width*2 || pitch%4 || std::uint64_t(pitch)*height>8*1024*1024)return nullptr;
    for(auto& frame:frames_)if(frame.owner==owner)return nullptr;
    for(auto& frame:frames_)if(!frame.owner){
        Reserve(frame.memory,frame.capacity,std::size_t(pitch)*height,DkMemBlockFlags_CpuCached|DkMemBlockFlags_GpuUncached);
        frame.owner=owner;frame.width=width;frame.height=height;frame.pitch=pitch;
        return frame.memory.getCpuAddr();
    }
    return nullptr;
}
bool CampaignCompute::ReleaseFrame(const void* owner,const void* pixels)noexcept{
    for(auto& frame:frames_)if(frame.owner && frame.owner==owner && frame.memory.getCpuAddr()==pixels){
        frame.owner=nullptr;
        return true;
    }
    return false;
}
CampaignCompute::Frame* CampaignCompute::FindFrame(const void* pixels,int width,int height,int pitch)noexcept{
    for(auto& frame:frames_)if(frame.owner && frame.memory.getCpuAddr()==pixels && frame.width==width && frame.height==height && frame.pitch==pitch)return &frame;
    return nullptr;
}
bool CampaignCompute::MatchesFrame(const void* pixels,int width,int height,int pitch)noexcept{
    return FindFrame(pixels,width,height,pitch)!=nullptr;
}
DkGpuAddr CampaignCompute::FrameSource(const void* pixels,int width,int height,int pitch){
    auto* frame=FindFrame(pixels,width,height,pitch);
    if(!frame)return DK_GPU_ADDR_INVALID;
    armDCacheFlush(frame->memory.getCpuAddr(),std::size_t(pitch)*height);
    return frame->memory.getGpuAddr();
}
void CampaignCompute::DispatchFrame(CampaignComputeProgram program,std::span<const std::uint32_t> input,
                                   const void* pixels,int width,int height,const CampaignFrameLayout& layout){
    auto* frame=FindFrame(pixels,width,height,layout.pitch);
    if(!frame || layout.left<0 || layout.top<0 || layout.width<=0 || layout.height<=0 ||
       std::int64_t(layout.left)+layout.width>width || std::int64_t(layout.top)+layout.height>height)
        throw std::invalid_argument("campaign frame region unavailable");
    auto* region=static_cast<std::byte*>(frame->memory.getCpuAddr())+layout.FirstByte();
    const auto bytes=layout.LastByte()-layout.FirstByte();
    // CPU writes are visible to the GPU and no dirty CPU lines remain while
    // compute owns the words. No caller accesses this mapping until waitIdle.
    armDCacheFlush(region,bytes);
    try {DispatchBuffer(program,input,layout.Pairs(),layout.height,frame->memory.getGpuAddr(),std::uint32_t(layout.pitch*height));}
    catch(...){armDCacheFlush(region,bytes);throw;}
    armDCacheFlush(region,bytes);
}
}
