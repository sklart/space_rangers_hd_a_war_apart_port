// SPDX-License-Identifier: GPL-2.0-or-later
#include "matrixgame_actual_draw_state.hpp"
#include "material_uniform_packet.hpp"
#include "material_fast_paths.hpp"
#include <cassert>
#include <bit>
#include <charconv>
#include <cstdio>
#include <map>
#include <optional>
#include <string>
#include <vector>
int main(int argc,char** argv){
 using namespace matrixgame_draw_audit;if(argc<2)return 2;
 using namespace srhd_awa::matrixgame::materials;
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
  const auto draws_at_start=total;
  for(unsigned i=0;i<header[3];++i){State state{};std::uint64_t count{};file.read(reinterpret_cast<char*>(&state),sizeof(state));file.read(reinterpret_cast<char*>(&count),sizeof(count));if(!file || !count)return 4;
   total+=count;++unique;
   try{
    Validate(state);
    const auto n=Build(state);
    const bool points=state.topology==1,lines=state.topology==2 || state.topology==3;
    const auto baseline=n.PrepareDraw(points,lines,state.multisample);
    const auto optimized=n.PrepareDraw(points,lines,state.multisample,0,true);
    const auto repeated=n.PrepareDraw(points,lines,state.multisample,0,true);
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
    if(order)fragments.emplace_back(std::in_place,material,n.PixelFog(),n.shade,false);
   }catch(const std::exception& e){++failures[e.what()];if(order)fragments.emplace_back();}
  }
  if(file.peek()!=std::char_traits<char>::eof())return 5;
  if(order){
   std::string line;
   if(!std::getline(order,line) || !line.starts_with("state,"))return 6;
   std::optional<uniform_packet::Fragment> previous;
   unsigned target{},count{},reused{};
   while(std::getline(order,line)){
    const auto separator=line.find(',');
    unsigned id{};
    if(separator==line.npos || std::from_chars(line.data(),line.data()+separator,id).ptr!=line.data()+separator || id>=fragments.size())return 7;
    auto begin=separator+1;
    for(int field=1;field<6 && begin!=0;++field)begin=line.find(',',begin)+1;
    const auto end=line.find(',',begin);
    unsigned current_target{};
    if(!begin || end==line.npos || std::from_chars(line.data()+begin,line.data()+end,current_target).ptr!=line.data()+end)return 8;
    if(!fragments[id])return 10;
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
  }
 }
 std::printf("actual HAL map state replay draws=%llu unique=%u failures=%zu CPU_ONLY NO_DEKO_GPU NO_SWITCH_HARDWARE\n",static_cast<unsigned long long>(total),unique,failures.size());
 std::printf("HAL_SHADER_REPLAY single_texture_draws=%llu extended_material_draws=%llu sampled_slots=%llu\n",
     static_cast<unsigned long long>(fast_draws),static_cast<unsigned long long>(extended_draws),
     static_cast<unsigned long long>(sampled_slots));
 for(const auto& [error,count]:failures)std::printf("REJECT unique=%u reason=%s\n",count,error.c_str());
 return total && failures.empty()?0:10;
}
