// SPDX-License-Identifier: GPL-2.0-or-later
#include "matrixgame_actual_draw_state.hpp"
#include "material_uniform_packet.hpp"
#include "material_fast_paths.hpp"
#include "legacy_battle_profiles.hpp"
#include "native_uniform_cache.hpp"
#include "native_sampler_set_cache.hpp"
#include "native_command_state_cache.hpp"
#include "native_image_set_cache.hpp"
#include "legacy_raster_viewport.hpp"
#include "packed_vertex.hpp"
#include <algorithm>
#include <cassert>
#include <bit>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>
namespace {
void CheckFiniteVertexGroups(){
 using namespace srhd_awa::matrixgame::materials;
 struct Layout {std::uint32_t fvf;std::array<unsigned,3> lanes;};
 constexpr Layout layouts[]{
  {0x002,{3,0,0}}, {0x004,{4,0,0}}, {0x112,{3,3,2}},
  {0x30102,{3,0,1}}, {0x10102,{3,0,3}}, {0x20102,{3,0,4}},
 };
 constexpr std::uint32_t finite[]{0x80000000u,0x00000001u,0x7f7fffffu,0xff7fffffu};
 constexpr std::uint32_t nonfinite[]{0x7f800000u,0xff800000u,0x7fc00000u,0x7f800001u,0xffc00001u};
 unsigned rejection_cases=0;
 for(const auto& layout:layouts){
  FixedVertexState state;
  state.Layout(layout.fvf);
  const auto stride=state.Stride();
  std::vector<std::byte> bytes(stride+1);
  auto record=std::span{bytes}.subspan(1); // unaligned source at end of allocation
  Vertex expected;
  expected.uv.fill({0,0,0,1});
  const std::array destinations{&expected.position,&expected.normal,&expected.uv[0]};
  std::size_t offset=0;
  for(std::size_t group=0;group<destinations.size();++group){
   for(unsigned lane=0;lane<layout.lanes[group];++lane){
    (*destinations[group])[lane]=std::bit_cast<float>(finite[lane]);
    std::memcpy(record.data()+offset,&finite[lane],sizeof(finite[lane]));
    offset+=sizeof(finite[lane]);
   }
  }
  assert(offset==stride);
  const auto actual=state.DecodeOne(record,stride);
  assert(std::memcmp(&actual,&expected,sizeof(actual))==0);
  for(std::size_t word=0;word<record.size();word+=sizeof(std::uint32_t)){
   std::uint32_t saved;
   std::memcpy(&saved,record.data()+word,sizeof(saved));
   for(const auto invalid:nonfinite){
    std::memcpy(record.data()+word,&invalid,sizeof(invalid));
    bool rejected=false;
    try{(void)state.DecodeOne(record,stride);}
    catch(const std::invalid_argument&){rejected=true;}
    assert(rejected);
    ++rejection_cases;
   }
   std::memcpy(record.data()+word,&saved,sizeof(saved));
  }
 }
 std::printf("VERTEX_FINITE layouts=%zu rejection_cases=%u\n",std::size(layouts),rejection_cases);
}
void CheckDrawRuleTransitions(){
 using srhd_awa::matrixgame::platform3g::NativeRenderState;
 auto check=[](const NativeRenderState& state,const char* expected){
  for(bool cached:{false,true}){
   std::string result;
   try{(void)state.PrepareDraw(false,false,0,0,true,cached);}
   catch(const std::exception& e){result=e.what();}
   assert(result==expected);
  }
 };
 NativeRenderState state;
 check(state,"");
 state.Render(26,1);state.Render(128,3);
 check(state,"native draw requires DITHERENABLE");
 auto snapshot=state;
 state.Render(26,0);
 check(state,"native draw requires WRAP0");
 check(snapshot,"native draw requires DITHERENABLE");
 state.Render(128,0);
 state.Render(195,0x80000000u); // Negative zero is a valid zero bias.
 check(state,"");
 state.Render(206,1);
 state.Render(27,0);
 check(state,"");
 state.Render(27,1);
 check(state,"native draw requires SEPARATEALPHABLENDENABLE");
 state.Render(206,0);
 state.registers[26]=1; // Canonical bitmap must never mask a diagnostic mutation.
 check(state,"native draw requires DITHERENABLE");
}
void CheckCombinerFactorTransitions(){
 using srhd_awa::matrixgame::platform3g::NativeRenderState;
 NativeRenderState state,control;
 auto prepare=[](const auto& value){return value.PrepareDraw(false,false,0,0,true,true).combiner;};
 for(auto* value:{&state,&control})value->combiner.Bind(0,true);
 const auto initial=prepare(state);
 (void)prepare(control);
 const auto snapshot=state;
 for(auto factor:{0x7f3399ccu,0x00000000u,0xffffffffu}){
  state.Render(60,factor,true);
  control.Render(60,factor);
  const auto current=prepare(state),reference=prepare(control);
  assert(current.stages==initial.stages && current.stages==reference.stages);
  assert(current.factor==reference.factor);
  assert(prepare(snapshot).factor==initial.factor);
 }
 state.combiner.Set(0,1,7);
 control.combiner.Set(0,1,7);
 state.Render(60,0x80000000u,true);
 control.Render(60,0x80000000u);
 assert(prepare(state).stages==prepare(control).stages && prepare(state).stages!=initial.stages);
 state.combiner.Bind(0,false);
 control.combiner.Bind(0,false);
 assert(prepare(state).stages==prepare(control).stages);
}
void CheckPreparedVertexTransitions(){
 using namespace srhd_awa::matrixgame;
 materials::FixedVertexState state;
 auto check=[](const auto& value){
  const auto cached=value.Prepare(true,true);
  const auto reference=value.Prepare(true);
  assert(std::memcmp(&cached,&reference,sizeof(cached))==0);
  assert(value.RasterViewport()==LegacyRasterViewport(reference.viewport));
  assert(value.RasterScissor()==LegacyRasterClip(reference.viewport));
  return cached;
 };
 check(state);
 platform3g::VideoLight light{};
 light.Type=3;light.Direction.x=1;light.Diffuse.r=1;
 state.Light(0,light);state.EnableLight(0,true);
 const auto original=check(state);
 const auto snapshot=state;
 auto view=materials::Identity();view[0]=0;view[1]=1;view[4]=-1;view[5]=0;
 state.Transform(2,view);
 assert(check(state).lights[0].direction!=original.lights[0].direction);
 light.Ambient.g=.5f;state.Light(0,light);
 assert(check(state).lights[0].ambient[1]==.5f);
 state.EnableLight(0,false);
 assert(check(state).lights[0].direction[3]==0);
 assert(check(snapshot).lights[0].direction==original.lights[0].direction);
 state.EnableLight(0,true);state.Viewport({7,8,640,480,0,1});
 assert(check(state).lights[0].direction[3]==1);
}
void CheckSamplerRules(){
 srhd_awa::matrixgame::platform3g::NativeRenderState state;
 state.combiner.Bind(0,true);
 state.Sampler(0,4,0xff00ff00u);
 const auto result=[](const auto& value,bool cached){
  try{(void)value.PrepareDraw(false,false,0,0,true,true,cached);}
  catch(const std::exception& e){return std::string(e.what());}
  return std::string{};
 };
 assert(result(state,true).empty());
 state.Sampler(0,11,1);
 state.Sampler(0,9,1);
 const auto snapshot=state;
 assert(result(state,true)==result(state,false) && result(state,true)=="native sampled texture requires MAXMIPLEVEL");
 state.Sampler(0,9,0);
 assert(result(state,true)=="native sampled texture requires SRGBTEXTURE");
 state.combiner.Bind(0,false);
 assert(result(state,true).empty());
 state.combiner.Bind(0,true);
 state.Sampler(0,11,0);
 assert(result(state,true).empty());
 assert(!result(snapshot,true).empty());
}
void CheckFogTransitions(){
 srhd_awa::matrixgame::platform3g::NativeRenderState state;
 const auto prepare=[](const auto& value){return value.PrepareDraw(false,false,0,0,true,true,true,true,true).fog;};
 auto expect=[&](const auto& value){
  const auto a=prepare(value),b=value.PixelFog();
  assert(std::memcmp(&a,&b,sizeof(a))==0);
 };
 state.Render(28,1);
 state.Render(35,1);
 state.Render(38,std::bit_cast<unsigned>(.125f));
 expect(state);expect(state);
 const auto old=state;
 auto perspective=srhd_awa::matrixgame::materials::Identity();
 perspective[11]=1;perspective[15]=0;
 state.vertex.Transform(3,perspective);
 assert(prepare(state).controls[2]==1 && prepare(old).controls[2]==0);
 state.Render(38,std::bit_cast<unsigned>(.5f));
 assert(prepare(state).parameters[2]==.5f && prepare(old).parameters[2]==.125f);
 perspective[3]=1;state.vertex.Transform(3,perspective);
 try{(void)prepare(state);assert(false);}catch(const srhd_awa::matrixgame::materials::Incomplete&){}
 state.Render(28,0);
 expect(state);
}
template<class Key>class UniformReplay {
 srhd_awa::matrixgame::platform3g::NativeUniformCache<Key> adjacent_,history_;
 std::vector<Key> uploads_;
 std::size_t begin_{};
 std::optional<std::uint64_t> bound_;
public:
 unsigned adjacent_hits{},history_hits{},history_binds{};
 void Draw(const Key& key){
  const auto address=uploads_.size();
  uploads_.push_back(key);
  auto use=[&](auto& cache,bool history,unsigned& hits){
   if(const auto found=cache.Find(key,history)){
    assert(*found>=begin_ && *found<address && std::memcmp(&uploads_.at(*found),&key,sizeof(Key))==0);
    ++hits;
    return *found;
   }else cache.Publish(key,address,history);
   return std::uint64_t(address);
  };
  use(adjacent_,false,adjacent_hits);
  const auto current=use(history_,true,history_hits);
  if(bound_!=current){bound_=current;++history_binds;}
 }
 void Rollover(){
  adjacent_.Invalidate();history_.Invalidate();
  bound_.reset();
  begin_=uploads_.size();
 }
};

// Model image uploads using the same cache and descriptor width as the
// renderer. The fixture supplies stable image IDs, not deko3d resources.
class CompactImageReplay {
 using Cache=srhd_awa::matrixgame::platform3g::NativeImageSetCache<std::uint64_t,8>;
 Cache cache_;
 unsigned address_{};
public:
 unsigned hits{}, descriptors{};
 void Rollover(){cache_.Invalidate();}
 void Draw(const Cache::Images& owners,unsigned sampled){
  const unsigned slots=std::max(1u,unsigned(std::bit_width(sampled)));
  const bool empty=std::none_of(owners.begin(),owners.end(),[](const auto& owner){return bool(owner);});
  std::uint64_t address{};
  const bool reused=empty?cache_.FindEmpty(slots).has_value():cache_.Find(owners,address,true,true,slots);
  if(reused){++hits;return;}
  descriptors+=slots;
  if(empty)cache_.PublishEmpty(address_++,slots);
  else cache_.Publish(owners,address_++,true,true,slots);
 }
};
}
int main(int argc,char** argv){
 using namespace matrixgame_draw_audit;if(argc<2)return 2;
 using namespace srhd_awa::matrixgame::materials;
 CheckFiniteVertexGroups();
 CheckDrawRuleTransitions();
 CheckCombinerFactorTransitions();
 CheckPreparedVertexTransitions();
 CheckSamplerRules();
 CheckFogTransitions();
 std::printf("HAL_PROFILE_MASKS reference=%llu release=%llu\n",
     static_cast<unsigned long long>(p::BattleOptions(p::RendererProfile::BenchmarkReference)),
     static_cast<unsigned long long>(p::BattleOptions(p::RendererProfile::Release)));
 std::map<std::string,unsigned> failures;
 std::uint64_t total{},fast_draws{},extended_draws{},sampled_slots{};unsigned unique{};
 for(int a=1;a<argc;++a){std::ifstream file(argv[a],std::ios::binary);std::array<std::uint32_t,4> header{};file.read(reinterpret_cast<char*>(header.data()),sizeof(header));
  if(!file || header[0]!=Magic || header[1]!=1 || header[2]!=sizeof(State) || header[3]>100000)return 3;
  const std::string path=argv[a];
  const auto filename=path.rfind("draw-states-");
  const auto extension=path.rfind(".bin");
  std::ifstream order;
  if(filename!=std::string::npos && extension!=std::string::npos)
   order.open(path.substr(0,filename)+"draw-order-"+path.substr(filename+12,extension-filename-12)+".csv");
  std::vector<std::optional<uniform_packet::Fragment>> fragments;
  std::vector<std::optional<VertexUniforms>> vertices;
  using SamplerKey=p::NativeSamplerSetCache::Key;
  std::vector<SamplerKey> samplers(header[3]);
  std::vector<p::NativeCommandStateCache::ColorKey> colors(header[3]);
  std::vector<p::NativeCommandStateCache::DepthKey> depths(header[3]);
  std::vector<bool> fog_enabled(header[3]);
  std::vector<std::uint64_t> remaining(header[3]);
  const auto draws_at_start=total;
  for(unsigned i=0;i<header[3];++i){State state{};std::uint64_t count{};file.read(reinterpret_cast<char*>(&state),sizeof(state));file.read(reinterpret_cast<char*>(&count),sizeof(count));if(!file || !count)return 4;
   total+=count;++unique;remaining[i]=count;
   try{
    Validate(state);
    const auto n=Build(state);
    const bool points=state.topology==1,lines=state.topology==2 || state.topology==3;
    const auto baseline=n.PrepareDraw(points,lines,state.multisample);
    const auto optimized=n.PrepareDraw(points,lines,state.multisample,0,true);
    const auto repeated=n.PrepareDraw(points,lines,state.multisample,0,true,true);
    const auto sampler_checked=n.PrepareDraw(points,lines,state.multisample,0,true,true,true,true,true);
    assert(sampler_checked.combiner.stages==repeated.combiner.stages);
    assert(sampler_checked.fill_mode==n.Render(8));
    assert(std::memcmp(&sampler_checked.fog,&repeated.fog,sizeof(repeated.fog))==0);
    assert(n.vertex.PackableLayout()==CanPackVertex(state.fvf));
    assert(baseline.stencil==optimized.stencil && optimized.stencil==repeated.stencil);
    std::array<std::byte,uniform_packet::MinimumBytes> a{},b{},c{};
    uniform_packet::Write(a,baseline.combiner,nullptr,baseline.fog,n.shade);
    uniform_packet::Write(b,optimized.combiner,nullptr,optimized.fog,n.shade);
    uniform_packet::Write(c,repeated.combiner,nullptr,repeated.fog,n.shade);
    assert(a==b && b==c);
    const auto& material=optimized.combiner;
    if(SelectSingleTexturePath(material))fast_draws+=count;
    else if(SelectExtendedTexturePath(material))extended_draws+=count;
    sampled_slots+=count*std::popcount(NeededVertexWork(material,n.vertex.Prepare())&255u);
    if(order){
     auto shader_material=material;
     const auto fast=SelectSingleTexturePath(material);
     shader_material.stages[0].alpha[3]|=fast?fast:SelectExtendedTexturePath(material);
     auto vertex=n.vertex.Prepare();
     const auto cached_vertex=n.vertex.Prepare(false,true);
     assert(std::memcmp(&vertex,&cached_vertex,sizeof(vertex))==0);
     assert(n.vertex.RasterViewport()==srhd_awa::matrixgame::LegacyRasterViewport(vertex.viewport));
     assert(n.vertex.RasterScissor()==srhd_awa::matrixgame::LegacyRasterClip(vertex.viewport));
     vertex.coordinates[0][3]=NeededVertexWork(shader_material,vertex);
     if(vertex.controls[0] && !(vertex.controls[3]&4))vertex.coordinates[1][3]=ActiveLightLimit(vertex);
     for(unsigned slot=0;slot<8;++slot)samplers[i][slot]=n.samplers[slot].Words();
     colors[i]=n.raster.Words();
     depths[i]={n.raster.depth_test,n.raster.depth_write,unsigned(n.raster.depth_compare),n.Stencil()};
     fog_enabled[i]=repeated.fog.controls[0]!=0;
     vertices.emplace_back(vertex);
     fragments.emplace_back(std::in_place,shader_material,n.PixelFog(),n.shade,false);
    }
   }catch(const std::exception& e){++failures[e.what()];if(order){fragments.emplace_back();vertices.emplace_back();}}
  }
  if(file.peek()!=std::char_traits<char>::eof())return 5;
  if(order){
   std::string line;
   if(!std::getline(order,line) || !line.starts_with("state,"))return 6;
   std::optional<uniform_packet::Fragment> previous;
   UniformReplay<uniform_packet::Fragment> fragment_history;
   UniformReplay<VertexUniforms> vertex_history;
   UniformReplay<std::array<std::uint64_t,8>> image_history;
   using ImageCache=p::NativeImageSetCache<std::uint64_t,8>;
   ImageCache extended_images;
   CompactImageReplay release_images;
   std::map<std::uint64_t,std::shared_ptr<std::uint64_t>> image_pool;
   std::vector<std::array<std::uint64_t,8>> extended_uploads;
   unsigned extended_image_hits{};
   unsigned descriptor_writes{},compact_descriptor_writes{},fog_draws{};
   unsigned full_depth{},compact_depth{},compact_stencil{};
   UniformReplay<SamplerKey> sampler_history;
   p::NativeSamplerSetCache sampled_cache;
   p::NativeCommandStateCache baseline_color,split_color;
   std::vector<SamplerKey> uploaded_samplers;
   unsigned sampled_hits{},full_color_commands{},split_color_commands{};
   unsigned target{},count{},reused{};
   while(std::getline(order,line)){
    const auto separator=line.find(',');
    unsigned id{};
    if(separator==line.npos || std::from_chars(line.data(),line.data()+separator,id).ptr!=line.data()+separator || id>=fragments.size())return 7;
    if(!remaining[id]){
     std::fprintf(stderr,"HAL draw order exceeds captured repetitions: %s state=%u\n",path.c_str(),id);
     return 9;
    }
    --remaining[id];
    auto begin=separator+1;
    for(int field=1;field<6 && begin!=0;++field)begin=line.find(',',begin)+1;
    const auto end=line.find(',',begin);
    unsigned current_target{};
    if(!begin || end==line.npos || std::from_chars(line.data()+begin,line.data()+end,current_target).ptr!=line.data()+end)return 8;
    if(!fragments[id] || !vertices[id])return 10;
    if(count%350==0){
     fragment_history.Rollover();vertex_history.Rollover();
     image_history.Rollover();sampler_history.Rollover();
     extended_images.Invalidate();
     release_images.Rollover();
     sampled_cache.Invalidate();
     baseline_color.Invalidate();split_color.Invalidate();
    }
    fragment_history.Draw(*fragments[id]);vertex_history.Draw(*vertices[id]);
    std::array<std::uint64_t,8> images{};
    std::istringstream fields(line);
    std::string word;
    for(unsigned column=0;column<17;++column)if(!std::getline(fields,word,','))return 11;
    for(unsigned slot=0;slot<8;++slot){
     if(!std::getline(fields,word,','))return 11;
     if(vertices[id]->coordinates[0][3]&(1u<<slot))images[slot]=std::stoull(word);
    }
    image_history.Draw(images);sampler_history.Draw(samplers[id]);
    ImageCache::Images owners{};
    for(unsigned slot=0;slot<8;++slot)if(images[slot]){
     auto& owner=image_pool[images[slot]];
     if(!owner)owner=std::make_shared<std::uint64_t>(images[slot]);
     owners[slot]=owner;
    }
    release_images.Draw(owners,vertices[id]->coordinates[0][3]&255u);
    std::uint64_t image_address{};
    if(extended_images.Find(owners,image_address,true,true)){
     assert(extended_uploads.at(image_address)==images);
     ++extended_image_hits;
    }else{
     extended_images.Publish(owners,extended_uploads.size(),true,true);
     extended_uploads.push_back(images);
     descriptor_writes+=8;
     const unsigned slots=std::max(1u,unsigned(std::bit_width((*vertices[id]).coordinates[0][3]&255u)));
     compact_descriptor_writes+=slots;
    }
    std::uint64_t sampler_address{};
    const auto mask=vertices[id]->coordinates[0][3]&255u;
    if(sampled_cache.FindSampled(samplers[id],mask,sampler_address,true)){
     for(unsigned slot=0;slot<8;++slot)
      if(mask&(1u<<slot))assert(uploaded_samplers.at(sampler_address)[slot]==samplers[id][slot]);
     ++sampled_hits;
    }else{
     sampled_cache.Publish(samplers[id],uploaded_samplers.size(),true);
     uploaded_samplers.push_back(samplers[id]);
    }
    if(baseline_color.NeedsColor(colors[id])){full_color_commands+=4;baseline_color.ColorBound(colors[id]);}
    const auto changed=split_color.ColorChanges(colors[id]);
    split_color_commands+=std::popcount(changed);
    if(changed)split_color.ColorBound(colors[id]);
    const auto& wanted_depth=depths[id];
    if(baseline_color.NeedsDepth(wanted_depth)){baseline_color.DepthBound(wanted_depth);++full_depth;}
    auto depth=wanted_depth;
    depth.stencil=wanted_depth.stencil.PipelineState();
    if(split_color.NeedsDepth(depth)){split_color.DepthBound(depth);++compact_depth;}
    const auto dynamic_stencil=wanted_depth.stencil.DynamicKey();
    if(wanted_depth.stencil.enabled && split_color.NeedsStencilMasks(dynamic_stencil)){
     split_color.StencilMasksBound(dynamic_stencil);++compact_stencil;
    }
    fog_draws+=fog_enabled[id];
    if(previous && target==current_target && *previous==*fragments[id]){
     ++reused;
     // Verify every byte of the reused fragment ranges matches a full upload.
     std::array<std::byte,uniform_packet::MinimumBytes> x{},y{};
     uniform_packet::Write(x,previous->material,nullptr,previous->fog,previous->controls[0]);
     uniform_packet::Write(y,fragments[id]->material,nullptr,fragments[id]->fog,fragments[id]->controls[0]);
     assert(x==y);
    }
    previous=fragments[id];target=current_target;++count;
   }
   if(count!=total-draws_at_start)return 9;
   std::printf("HAL_FRAGMENT_REPLAY draws=%u consecutive_equal=%u max_arena_bytes_saved=%u PRIMARY_COLOR_MODEL\n",
       count,reused,reused*uniform_packet::VertexOffset);
   std::printf("HAL_UNIFORM_HISTORY fragment=%u->%u vertex=%u->%u MODEL_350_DRAWS_PER_LIST\n",
       fragment_history.adjacent_hits,fragment_history.history_hits,vertex_history.adjacent_hits,vertex_history.history_hits);
   std::printf("HAL_DESCRIPTOR_HISTORY images=%u->%u samplers=%u->%u MODEL_350_DRAWS_PER_LIST\n",
       image_history.adjacent_hits,image_history.history_hits,sampler_history.adjacent_hits,sampler_history.history_hits);
   std::printf("HAL_V56_STATE sampler_hits=%u->%u color_commands=%u->%u RGBA_MODEL_350_DRAWS_PER_LIST\n",
       sampler_history.history_hits,sampled_hits,full_color_commands,split_color_commands);
   std::printf("HAL_V57_IMAGES hits=%u->%u MODEL_350_DRAWS_PER_LIST\n",
       image_history.history_hits,extended_image_hits);
   std::printf("HAL_V62_FRAGMENT uploads=%u binds=%u MODEL_350_DRAWS_PER_LIST\n",
       count-fragment_history.history_hits,fragment_history.history_binds);
   std::printf("HAL_V63 descriptors=%u->%u depth=%u->%u stencil=%u->%u fog_draws=%u MODEL_350_DRAWS_PER_LIST\n",
       descriptor_writes,compact_descriptor_writes,full_depth,compact_depth,full_depth,compact_stencil,fog_draws);
   if(std::any_of(remaining.begin(),remaining.end(),[](auto count){return count!=0;})){
    std::fprintf(stderr,"HAL draw order omits captured repetitions: %s\n",path.c_str());
    return 9;
   }
   static_assert(p::BattleV43Mask==33554303u && p::BattleOptions(p::RendererProfile::Release)==p::BattleV63Mask);
   static_assert(p::BattleOptions(p::RendererProfile::BenchmarkReference)==(p::BattleV43Mask & 0x00ffffffu));
   static_assert((p::BattleV43Mask&(p::DescriptorHistory|p::SplitColorCommands|p::CompactImageDescriptors))==0);
   constexpr auto measured_release=p::DescriptorHistory|p::ExtendedImageHistory|p::CompactImageDescriptors|
       p::EmptyImageSet|p::SampledSamplerKeys|p::SplitColorCommands|p::SplitStencilCommands;
   static_assert((p::ReleaseBattleOptions&measured_release)==measured_release);
   std::printf("HAL_PROFILE_COMPARISON draws=%u image_sets=%u->%u image_descriptors=%u->%u sampler_sets=%u->%u color_commands=%u->%u depth_binds=%u->%u stencil_updates=%u->%u MODEL_350_DRAWS_PER_LIST\n",
       count,count-image_history.adjacent_hits,count-release_images.hits,
       8u*(count-image_history.adjacent_hits),release_images.descriptors,
       count-sampler_history.adjacent_hits,count-sampled_hits,
       full_color_commands,split_color_commands,full_depth,compact_depth,full_depth,compact_stencil);
  }
 }
 std::printf("actual HAL map state replay draws=%llu unique=%u failures=%zu CPU_ONLY NO_DEKO_GPU NO_SWITCH_HARDWARE\n",static_cast<unsigned long long>(total),unique,failures.size());
 std::printf("HAL_SHADER_REPLAY single_texture_draws=%llu extended_material_draws=%llu sampled_slots=%llu\n",
     static_cast<unsigned long long>(fast_draws),static_cast<unsigned long long>(extended_draws),
     static_cast<unsigned long long>(sampled_slots));
 for(const auto& [error,count]:failures)std::printf("REJECT unique=%u reason=%s\n",count,error.c_str());
 return total && failures.empty()?0:10;
}
