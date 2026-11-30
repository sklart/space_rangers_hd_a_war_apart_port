#include "native_draw_upload.hpp"
#include "native_gpu_upload_arena.hpp"
#include "native_sampler_set_cache.hpp"
#include "native_draw_batch.hpp"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
namespace p=srhd_awa::matrixgame::platform3g;
namespace dk::detail{struct Device{};struct MemBlock{std::vector<std::byte> data;DkGpuAddr gpu;};}
dk::detail::Device device;std::vector<DkMemBlock> live;
extern "C" DkMemBlock dkMemBlockCreate(const DkMemBlockMaker* m){auto* b=new dk::detail::MemBlock{std::vector<std::byte>(m->size,std::byte{0xa5}),0x10000000};live.push_back(b);return b;}
extern "C" void dkMemBlockDestroy(DkMemBlock b){auto it=std::find(live.begin(),live.end(),b);assert(it!=live.end());live.erase(it);delete b;}
extern "C" void* dkMemBlockGetCpuAddr(DkMemBlock b){return b->data.data();}
extern "C" DkGpuAddr dkMemBlockGetGpuAddr(DkMemBlock b){return b->gpu;}
extern "C" std::uint32_t dkMemBlockGetSize(DkMemBlock b){return std::uint32_t(b->data.size());}
auto Allocate(std::uint64_t bytes){const auto n=(bytes+4095)&~std::uint64_t(4095);return dk::MemBlockMaker{&device,std::uint32_t(n)}.create();}
template<class F>void Reject(F f){bool rejected=false;try{f();}catch(const std::exception&){rejected=true;}assert(rejected);}
int main(){
 p::NativeGpuUploadArena<dk::UniqueMemBlock> arena;p::NativeSamplerSetCache cache;
 for(unsigned v:{1u,4u,16u,192u,576u,4095u,4096u,4097u,8192u,65537u})
 for(unsigned n:{0u,2u,4u,6u,4095u,4096u,4097u,32769u}){
  const auto full=p::NativeDrawUpload::PlanArena(v,n,true,true),compact=p::NativeDrawUpload::PlanArena(v,n,true,false);
  assert(full.bytes==compact.bytes+256 && compact.images==compact.samplers);
  assert(compact.uniforms>=compact.images+8*sizeof(DkImageDescriptor));
  assert(compact.bytes>=compact.uniforms+p::NativeDrawUpload::ArenaUniformBytes);
 }
 std::vector<std::byte> vertices(192*5,std::byte{0x37}),indices(12,std::byte{0x51});
 std::uint64_t baseline=0,packed=0,omitted=0,drains=0;unsigned batch_draws=0;
 for(unsigned draw=0;draw<6000;++draw){
  const auto v=192u*(1+draw%5),n=draw%3?12u:0u;auto vb=std::span(vertices).first(v),ib=std::span(indices).first(n);
  p::NativeSamplerSetCache::Key key{};key[0][0]=draw/127;std::uint64_t sampler{};bool reuse=cache.Find(key,sampler);
  auto layout=p::NativeDrawUpload::PlanArena(v,n,true,!reuse);
  if(batch_draws==2048 || (arena.HasBlock()&&!arena.Fits(layout.bytes))){
   cache.Invalidate();auto completed=arena.Retire();completed=nullptr;assert(live.empty() && !cache.Find(key,sampler));
   ++drains;batch_draws=0;reuse=false;layout=p::NativeDrawUpload::PlanArena(v,n,true,true);
  }
  if(!arena.HasBlock())arena.Ensure(layout.bytes,p::NativeDrawBatch::ByteLimit,Allocate);
  const auto slice=arena.Append(layout.bytes,p::NativeDrawUpload::ArenaSliceAlignment);
  const auto plan=p::NativeDrawUpload::PrepareArena(v,n,true,!reuse);assert(plan.layout()==layout);
  Reject([&]{p::NativeDrawUpload wrong{slice.cpu,slice.gpu,std::uint32_t(slice.bytes),vb.first(v-1),ib,plan};});
  Reject([&]{p::NativeDrawUpload short_slice{slice.cpu,slice.gpu,std::uint32_t(slice.bytes-1),vb,ib,plan};});
  p::NativeDrawUpload upload{slice.cpu,slice.gpu,std::uint32_t(slice.bytes),vb,ib,plan};
  const auto expected=std::byte((draw/127)%251+1);DkSamplerDescriptor descriptor;std::memset(&descriptor,std::to_integer<int>(expected),sizeof(descriptor));
  if(reuse){Reject([&]{upload.Samplers();});Reject([&]{upload.WriteSampler(0,descriptor);});++omitted;}
  else{for(unsigned slot=0;slot<8;++slot)upload.WriteSampler(slot,descriptor);sampler=upload.Samplers();cache.Publish(key,sampler);}
  assert(live.size()==1 && sampler>=live[0]->gpu);const auto off=std::size_t(sampler-live[0]->gpu);
  assert(off+8*sizeof(descriptor)<=live[0]->data.size());
  for(std::size_t i=0;i<8*sizeof(descriptor);++i)assert(live[0]->data[off+i]==expected);
  DkImageDescriptor image{};upload.WriteImage(0,image);auto uniform=upload.UniformStorage();std::fill(uniform.begin(),uniform.end(),std::byte{0x71});
  assert(std::equal(vb.begin(),vb.end(),slice.cpu));assert(std::equal(ib.begin(),ib.end(),slice.cpu+layout.indices));
  assert(upload.Images()%DK_IMAGE_DESCRIPTOR_ALIGNMENT==0 && upload.UniformAddress()%DK_UNIFORM_BUF_ALIGNMENT==0);
  if(draw%113==0){auto moved=std::move(upload);Reject([&]{upload.Vertices();});
   if(reuse)Reject([&]{moved.Samplers();});else assert(moved.Samplers()==sampler);}
  baseline+=p::NativeDrawUpload::PlanArena(v,n,true,true).bytes;packed+=layout.bytes;++batch_draws;
 }
 cache.Invalidate();auto completed=arena.Retire();completed=nullptr;assert(live.empty());
 assert(omitted>5800 && packed<baseline && drains>0);
 std::printf("SAMPLER OMIT PASS draws=6000 omitted=%llu drains=%llu saved_bytes=%llu; MOCK SDK ONLY\n",(unsigned long long)omitted,(unsigned long long)drains,(unsigned long long)(baseline-packed));
}
