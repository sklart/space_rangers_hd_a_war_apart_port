#include "native_command_state_cache.hpp"
#include "legacy_battle_profiles.hpp"
#include "../port/matrixgame/deko/raster_state.hpp"
#include <array>
#include <cassert>
#include <cstdio>
using srhd_awa::matrixgame::platform3g::NativeCommandStateCache;
int main(){
 using namespace srhd_awa::matrixgame::platform3g;
 static_assert(BattleCoreOptions == BattleV42Mask);
 static_assert(BattleOptions(RendererProfile::BenchmarkControl) == BattleV62Mask);
 static_assert(BattleOptions(RendererProfile::BenchmarkReference) == (BattleV43Mask & 0x00ffffffu));
 static_assert(BattleOptions(RendererProfile::Release) == BattleV63Mask);
 static_assert(ParseBenchmarkProfile("reference\r\n") == RendererProfile::BenchmarkReference);
 static_assert(ParseBenchmarkProfile("1\n") == RendererProfile::BenchmarkControl);
 static_assert(ParseBenchmarkProfile("reference-other") == RendererProfile::Release);
 static_assert(ParseBenchmarkProfile("") == RendererProfile::Release);
 NativeOptimizationMask mask{7};
 const auto previous=mask.Exchange(BattleV47Mask);
 assert(previous==7 && unsigned(mask)==268435327u);
 for(unsigned flag:{AssociativeGeometry,FusedIndexedGather,UniformHistory,DescriptorHistory})assert(mask&flag);
 assert(mask.Exchange(BattleV42Mask)==BattleV47Mask);
 assert(!(mask&ExtendedBattleOptimizations));
 assert(mask.Exchange(previous)==BattleV42Mask && unsigned(mask)==7);
 const auto future=1u<<31;
 assert(mask.Exchange(future)==7 && unsigned(mask)==future);
 assert(mask.Exchange(previous)==future && unsigned(mask)==7);
 assert(mask.Exchange(BattleV48Mask)==7 && unsigned(mask)==536870783u);
 assert(mask&OpportunisticSubmission);
 assert(mask.Exchange(BattleV47Mask)==BattleV48Mask && !(mask&OpportunisticSubmission));
 assert(mask.Exchange(BattleV49Mask)==BattleV47Mask && unsigned(mask)==1073741695u);
 assert(mask&CachedPrimaryTargets);
 assert(mask.Exchange(BattleV50Mask)==BattleV49Mask && unsigned(mask)==2147483519u);
 assert(mask&ReuseIndexedVertexStorage);
 assert(mask.Exchange(BattleV51Mask)==BattleV50Mask && unsigned(mask)==4294967167u);
 assert(mask&CachedDrawValidation);
 assert(mask.Exchange(BattleV53Mask)==BattleV51Mask && OptimizationBits(mask)==8589934463ull);
 assert((mask&RepeatedSmallResidentMeshes) && (mask&CachedDrawValidation));
 assert(mask.Exchange(0)==BattleV53Mask && OptimizationBits(mask)==0);
 assert(mask.Exchange(BattleV54Mask)==0 && OptimizationBits(mask)==17179869055ull);
 assert((mask&ReuseDecodedVertexRanges) && (mask&RepeatedSmallResidentMeshes));
 assert(mask.Exchange(BattleV55Mask)==BattleV54Mask && OptimizationBits(mask)==34359738239ull);
 assert(mask&RetainCombinerOnFactorChange);
 assert(mask.Exchange(BattleV56Mask)==BattleV55Mask && OptimizationBits(mask)==274877906815ull);
 assert(mask.Exchange(BattleV57Mask)==BattleV56Mask && OptimizationBits(mask)==2199023255423ull);
 assert(mask.Exchange(BattleV58Mask)==BattleV57Mask && OptimizationBits(mask)==8796093022079ull);
 assert(mask.Exchange(BattleV61Mask)==BattleV58Mask && OptimizationBits(mask)==281474976710527ull);
 assert(mask.Exchange(BattleV62Mask)==BattleV61Mask && OptimizationBits(mask)==1125899906842495ull);
 assert(mask.Exchange(BattleV63Mask)==BattleV62Mask && OptimizationBits(mask)==9007199254740863ull);
 NativeCommandStateCache cache;
 {
  srhd_awa::matrixgame::MeshStencilState stencil;
  stencil.reference=0x101;stencil.read_mask=0x1aa;stencil.write_mask=0x255;
  assert(stencil.DynamicKey()==0x55aa01 && stencil.PipelineState()==srhd_awa::matrixgame::MeshStencilState{});
  stencil.enabled=true;
  stencil.clockwise={3,4,5,6};
  stencil.counterclockwise={7,8,1,2};
  auto pipeline=stencil.PipelineState();
  assert(pipeline.Face(true)==stencil.Face(true) && pipeline.Face(false)==stencil.Face(false));
  stencil.two_sided=true;
  assert(stencil.PipelineState().Face(false)==stencil.counterclockwise);
  stencil.two_sided=false;
  stencil.reference=13;
  assert(stencil.PipelineState()==pipeline);
  cache.StencilMasksBound(stencil.DynamicKey());
  assert(!cache.NeedsStencilMasks(stencil.DynamicKey()));
  cache.Invalidate();
  assert(cache.NeedsStencilMasks(stencil.DynamicKey()));
 }
 {
  using C=NativeCommandStateCache;
  srhd_awa::matrixgame::MeshRasterState r;
  assert(cache.ColorChanges(r.Words())==C::AllColorCommands);
  cache.ColorBound(r.Words());
  r.depth_write=false;
  r.alpha_compare=srhd_awa::matrixgame::RasterCompare::Equal;
  assert(cache.NeedsColor(r.Words()) && cache.ColorChanges(r.Words())==0);
  r.alpha_test=true;
  assert(cache.ColorChanges(r.Words())==C::ColorState);
  cache.ColorBound(r.Words());
  r.color_write=1;r.alpha_reference=9;
  assert(cache.ColorChanges(r.Words())==(C::ColorWrite|C::AlphaRef));
  cache.ColorBound(r.Words());
  r.operation=srhd_awa::matrixgame::RasterBlendOperation::Maximum;
  assert(cache.ColorChanges(r.Words())==C::BlendState);
  cache.Invalidate();
  assert(cache.ColorChanges(r.Words())==C::AllColorCommands);
 }
 const std::array<float,4> a{.5f,.5f,1280,720},b{10.5f,.5f,100,80};
 assert(cache.NeedsVertexLayout() && cache.NeedsViewport(a));
 cache.VertexLayoutBound();cache.ViewportBound(a);
 assert(cache.NeedsVertexLayout(128));cache.VertexLayoutBound(128);
 assert(!cache.NeedsVertexLayout(128) && cache.NeedsVertexLayout(72));
 cache.VertexLayoutBound(72);
 assert(!cache.NeedsVertexLayout(72) && cache.NeedsVertexLayout(80) && cache.NeedsVertexLayout(128));
 assert(cache.NeedsVertexLayout());
 cache.VertexLayoutBound();
 for(unsigned i=0;i<1000;++i)assert(!cache.NeedsVertexLayout() && !cache.NeedsViewport(a));
 assert(cache.NeedsViewport(b));cache.ViewportBound(b);
 assert(!cache.NeedsViewport(b) && cache.NeedsViewport(a));
 cache.Invalidate(); // new command recording or external gamma renderer
 assert(cache.NeedsVertexLayout() && cache.NeedsViewport(b));
 cache.VertexLayoutBound();cache.ViewportBound(b);
 cache.Invalidate();assert(cache.NeedsVertexLayout() && cache.NeedsViewport(b));
 const std::array<unsigned,4> clip{0,0,1280,720};
 assert(cache.NeedsScissor(clip));cache.ScissorBound(clip);assert(!cache.NeedsScissor(clip));
 cache.InvalidateScissor();assert(cache.NeedsScissor(clip));
 assert(cache.NeedsMultisample());cache.MultisampleBound();assert(!cache.NeedsMultisample());
 cache.Invalidate();assert(cache.NeedsMultisample());
 assert(cache.NeedsMaterialBindings());cache.MaterialBindingsBound();assert(!cache.NeedsMaterialBindings());
 cache.Invalidate();assert(cache.NeedsMaterialBindings());
 const std::array<std::uint32_t,2> raster{1,3},other{2,3};
 assert(cache.NeedsRaster(raster));cache.RasterBound(raster);assert(!cache.NeedsRaster(raster) && cache.NeedsRaster(other));
 cache.Invalidate();assert(cache.NeedsRaster(raster));
 std::array<std::uint32_t,11> color{};assert(cache.NeedsColor(color));cache.ColorBound(color);assert(!cache.NeedsColor(color));
 for(unsigned i=0;i<color.size();++i){auto changed=color;changed[i]=1;assert(cache.NeedsColor(changed));}
 cache.Invalidate();assert(cache.NeedsColor(color));
 assert(cache.NeedsLineState());cache.LineStateBound();assert(!cache.NeedsLineState());
 cache.Invalidate();assert(cache.NeedsLineState());
 NativeCommandStateCache::DepthKey depth{true,true,4,{}};
 assert(cache.NeedsDepth(depth));cache.DepthBound(depth);assert(!cache.NeedsDepth(depth));
 auto different=depth;different.depth_test=false;assert(cache.NeedsDepth(different));
 different=depth;different.depth_write=false;assert(cache.NeedsDepth(different));
 different=depth;different.depth_compare=5;assert(cache.NeedsDepth(different));
 different=depth;different.stencil.enabled=true;assert(cache.NeedsDepth(different));
 different=depth;different.stencil.two_sided=true;assert(cache.NeedsDepth(different));
 different=depth;different.stencil.clockwise.pass=2;assert(cache.NeedsDepth(different));
 different=depth;different.stencil.counterclockwise.compare=2;assert(cache.NeedsDepth(different));
 different=depth;different.stencil.reference=3;assert(cache.NeedsDepth(different));
 different=depth;different.stencil.read_mask=7;assert(cache.NeedsDepth(different));
 different=depth;different.stencil.write_mask=7;assert(cache.NeedsDepth(different));
 cache.Invalidate();assert(cache.NeedsDepth(depth));
 assert(cache.NeedsSamplerSet(0x1000));cache.SamplerSetBound(0x1000);
 assert(!cache.NeedsSamplerSet(0x1000) && cache.NeedsSamplerSet(0x2000));
 cache.Invalidate();assert(cache.NeedsSamplerSet(0x1000));
 assert(cache.NeedsImageSet(0x3000));cache.ImageSetBound(0x3000);
 assert(!cache.NeedsImageSet(0x3000) && cache.NeedsImageSet(0x4000));
 assert(cache.NeedsImageSet(0x3000,3));
 cache.ImageSetBound(0x3000,3);
 assert(cache.NeedsImageSet(0x3000,8));
 cache.Invalidate();assert(cache.NeedsImageSet(0x3000));
 cache.VertexUniformsBound(0x4000);
 cache.VertexBufferBound(0x5000,192);cache.IndexBufferBound(0x6000,2);
 assert(!cache.NeedsVertexUniforms(0x4000) && cache.NeedsVertexUniforms(0x4100));
 assert(!cache.NeedsVertexBuffer(0x5000,192) && cache.NeedsVertexBuffer(0x5000,384));
 assert(!cache.NeedsIndexBuffer(0x6000,2) && cache.NeedsIndexBuffer(0x6000,4));
 cache.Invalidate();
 assert(cache.NeedsVertexUniforms(0x4000) && cache.NeedsVertexBuffer(0x5000,192) && cache.NeedsIndexBuffer(0x6000,2));
 // Replay changing viewports, recorder resets, and a foreign renderer. The
 // observed device state at every draw must match unconditional commands.
 std::array<float,4> gpu{};bool gpu_layout=false,gpu_material=false;std::array<std::uint32_t,2> gpu_raster{};
 NativeCommandStateCache::DepthKey gpu_depth{};std::uint64_t gpu_sampler=0,gpu_image=0;
 unsigned viewport_emits=0,layout_emits=0,material_emits=0,raster_emits=0;
 for(unsigned i=0;i<4096;++i){
  if(i%97==0){cache.Invalidate();gpu={-1,-1,1,1};gpu_layout=false;gpu_material=false;gpu_raster={0,0};gpu_depth={};gpu_sampler=0;gpu_image=0;}
  if(i%113==0){cache.Invalidate();gpu={0,0,1,1};gpu_layout=false;gpu_material=false;gpu_raster={0,0};gpu_depth={};gpu_sampler=0;gpu_image=0;}
  const auto desired=(i/31)%2?a:b;
  if(cache.NeedsViewport(desired)){gpu=desired;cache.ViewportBound(desired);++viewport_emits;}
  if(cache.NeedsVertexLayout()){gpu_layout=true;cache.VertexLayoutBound();++layout_emits;}
  if(cache.NeedsMaterialBindings()){gpu_material=true;cache.MaterialBindingsBound();++material_emits;}
  const auto wanted=(i/19)%2?raster:other;
  if(cache.NeedsRaster(wanted)){gpu_raster=wanted;cache.RasterBound(wanted);++raster_emits;}
  auto wanted_depth=depth;if((i/23)%2)wanted_depth.stencil.reference=7;
  if(cache.NeedsDepth(wanted_depth)){gpu_depth=wanted_depth;cache.DepthBound(wanted_depth);}
  const std::uint64_t wanted_sampler=(i/29)%2?0x1000:0x2000;
  if(cache.NeedsSamplerSet(wanted_sampler)){gpu_sampler=wanted_sampler;cache.SamplerSetBound(wanted_sampler);}
  const std::uint64_t wanted_image=(i/17)%2?0x3000:0x4000;
  if(cache.NeedsImageSet(wanted_image)){gpu_image=wanted_image;cache.ImageSetBound(wanted_image);}
  assert(gpu==desired && gpu_layout && gpu_material && gpu_raster==wanted && gpu_depth==wanted_depth && gpu_sampler==wanted_sampler && gpu_image==wanted_image);
 }
 assert(viewport_emits<4096 && layout_emits<4096 && material_emits<4096 && raster_emits<4096);
 std::puts("command-state cache reuse and recording/external invalidation PASS; GPU NOT RUN");
}
