// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "native_profile_clock.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
namespace srhd_awa::matrixgame::frame_profiler {
enum class Component:unsigned {BeforeDraw,DrawObjects,DrawLandscape,DrawLandscapeSurfaces,DrawWater,DrawShadows,DrawEffects,Draw,
 InputPumpToDrawComplete,LateAimToPresentComplete,Count};
inline constexpr std::array<const char*,unsigned(Component::Count)> names{
 "BeforeDraw","DrawObjects","DrawLandscape","DrawLandscapeSurfaces","DrawWater","DrawShadows","DrawEffects","Draw",
 "InputPumpToDrawComplete","LateAimToPresentComplete"};
struct Entry {std::uint64_t calls{},total_us{},max_us{};};
inline thread_local std::array<Entry,unsigned(Component::Count)> entries{};
inline void Observe(Component component,std::uint64_t elapsed) noexcept {
 auto& value=entries[unsigned(component)];++value.calls;value.total_us+=elapsed;value.max_us=std::max(value.max_us,elapsed);
}
class Scope {
 Component component_;profile_clock::Timestamp start_;int exceptions_;
public:
 explicit Scope(Component c)noexcept:component_(c),start_(profile_clock::Now()),exceptions_(std::uncaught_exceptions()){}
 ~Scope(){
  const auto elapsed=profile_clock::ElapsedMicroseconds(start_,profile_clock::Now());
  Observe(component_,elapsed);
  if(std::uncaught_exceptions()>exceptions_)std::fprintf(stderr,"[MATRIX_FRAME] exception component=%s elapsed_us=%llu\n",names[unsigned(component_)],(unsigned long long)elapsed);
 }
};
inline void Reset() noexcept {
 entries={};
}
inline void Report(std::uint64_t elapsed_ms){
 for(unsigned i=0;i<entries.size();++i){auto& value=entries[i];if(!value.calls)continue;
  std::fprintf(stderr,"[MATRIX_FRAME] window_ms=%lld component=%s calls=%llu avg_us=%llu max_us=%llu\n",
   (long long)elapsed_ms,names[i],(unsigned long long)value.calls,(unsigned long long)(value.total_us/value.calls),(unsigned long long)value.max_us);
  value={};
 }
}
}
