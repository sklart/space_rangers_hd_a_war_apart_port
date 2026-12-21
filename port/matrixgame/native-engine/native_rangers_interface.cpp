// SPDX-License-Identifier: GPL-2.0-or-later
#include "native_rangers_interface.hpp"
#include "native_rangers_support.hpp"
#include "native_rangers_services.hpp"
#include "rangers_exception_boundary.hpp"
#include "engine_callbacks.hpp"
#include "MatrixGame.h"
#include "MatrixMap.hpp"
#include "CException.hpp"
#include "utils.hpp"
#include "units/Robot.hpp"
#include <stdexcept>
#ifdef __SWITCH__
#include "native_rangers_canvas.hpp"
#include <switch.h>
#include <cstdio>
#include "platform_switch.hpp"
#include "rangers_caller_presentation.hpp"
#endif
namespace srhd_awa::matrixgame {
static_assert(SUPE_OK==0 && SUPE_DIRECTX==1 && SUPE_VIDEODRIVER==2 && SUPE_VIDEOHARDWARE==3);
struct NativeRangersInterface::State {
 platform3g::Device& device;
#ifdef __SWITCH__
 // Outlives Run/callback owners; removed before the borrowed device dies.
 std::unique_ptr<RangersCallerPresentation> caller;
 std::unique_ptr<NativeRangersCanvas> canvas;
#endif
 std::unique_ptr<NativeRangersRunBinding> run;
 std::unique_ptr<EngineCallbacks> callbacks;
 std::unique_ptr<NativeRangersServicesScope> services;
 Robot::TRobotInterfacePrefix table{};bool running{};
 explicit State(const NativeGameOptions& input):device(input.device){
  if(input.services)throw std::invalid_argument("native Robot interface initializes its own copied callback table");
#ifdef __SWITCH__
  auto* deko=dynamic_cast<platform3g::DekoDevice*>(&device);
  if(!deko)throw std::invalid_argument("Switch Robot interface requires the real deko canvas provider");
  auto* window=dynamic_cast<platform3g::SwitchWindow*>(&input.window);
  if(!window)throw std::invalid_argument("Switch Robot interface requires the real native window");
  caller=std::make_unique<RangersCallerPresentation>(*window,device,RangersCallerPresentation::AcquireWindow{},[window]{
   platform3g::CheckDeviceResult(static_cast<platform3g::DeviceResult>(window->LastVisibilityRestoreResult()),"Rangers caller window visibility restore");
  });
  canvas=std::make_unique<NativeRangersCanvas>(*deko, input.arcade_gpu_polygons, input.campaign_gpu_planets, input.campaign_gpu_alpha, input.campaign_gpu_sprites,input.campaign_gpu_frame,input.campaign_gpu_ui);
#endif
  run=std::make_unique<NativeRangersRunBinding>(input);BuildTable();
 }
 explicit State(const OriginalGameOptions& input):device(RequireDevice(input)){
  run=std::make_unique<NativeRangersRunBinding>(input,RangersLegacyReferenceTag{});BuildTable();
 }
 static platform3g::Device& RequireDevice(const OriginalGameOptions& input){if(!input.device_provider)throw std::invalid_argument("native Robot reference interface has no real device");return *input.device_provider;}
 void BuildTable(){table.Initialize=Robot::TRobotInitialize(&Initialize);table.Finalize=Robot::TRobotAction(&Finalize);table.Support=Robot::TRobotSupportQuery(&Support);table.Run=Robot::TRobotRun(&Run);}
};
thread_local NativeRangersInterface::State* NativeRangersInterface::active_{};
NativeRangersInterface::State& NativeRangersInterface::Current(){if(!active_)throw std::logic_error("native Robot interface is not bound on this thread");return *active_;}
NativeRangersInterface::NativeRangersInterface(const NativeGameOptions& options){
 if(active_ || Robot::RobotInterface || Robot::RobotModule || g_MatrixMap)throw std::logic_error("native Robot interface requires an unbound stopped caller");
 state_=std::make_unique<State>(options);active_=state_.get();
}
NativeRangersInterface::NativeRangersInterface(const OriginalGameOptions& options,RangersLegacyReferenceTag){
 if(active_ || Robot::RobotInterface || Robot::RobotModule || g_MatrixMap)throw std::logic_error("native Robot interface requires an unbound stopped caller");
 state_=std::make_unique<State>(options);active_=state_.get();
}
NativeRangersInterface::~NativeRangersInterface(){
 if(active_!=state_.get())std::terminate();
 try{Finalize();}catch(...){std::terminate();}active_=nullptr;
}
const Robot::TRobotInterfacePrefix& NativeRangersInterface::Table()const noexcept{return state_->table;}
void NativeRangersInterface::Install(const Robot::TRobotCallbacks& input){
 if(active_!=state_.get() || Robot::RobotInterface)throw std::logic_error("native Robot interface already installed or inactive");
 auto copy=input;Initialize(&copy);
 try{const auto result=Support();if(result!=SUPE_OK)throw platform3g::Unsupported("native Robot renderer support code "+std::to_string(result));}
 catch(...){Finalize();throw;}
 Robot::RobotInterface=&state_->table;
}
void PAS_STDCALL NativeRangersInterface::Initialize(Robot::PRobotCallbacks input){
 auto& state=Current();if(!input)throw std::invalid_argument("native Robot Initialize requires callbacks");
 if(state.callbacks || state.services || state.running || g_MatrixMap)throw std::logic_error("native Robot callbacks are already initialized or game is active");
 auto callbacks=std::make_unique<EngineCallbacks>(*input);
 auto services=std::make_unique<NativeRangersServicesScope>(*EngineCallbacks::Table());
 state.callbacks=std::move(callbacks);state.services=std::move(services);
}
void PAS_STDCALL NativeRangersInterface::Finalize(){
 auto& state=Current();if(state.running || g_MatrixMap)throw std::logic_error("native Robot Finalize while game is active");
 if(Robot::RobotInterface && Robot::RobotInterface!=&state.table)throw std::logic_error("native Robot interface replaced by another owner");
 if(Robot::RobotInterface==&state.table)Robot::RobotInterface=nullptr;
 state.services.reset();state.callbacks.reset();
}
std::int32_t PAS_STDCALL NativeRangersInterface::Support(){return ClassifyRangersSupport(QueryRangersSupport(Current().device));}
std::int32_t PAS_STDCALL NativeRangersInterface::Run(std::uint32_t module,std::uint32_t window,char16_t* map,
 Robot::PRobotDisplaySettings settings,char16_t* language,char16_t* start,char16_t* win,char16_t* loss,
 char16_t* planet,aGalaxyStruct::PPlanetBattleStatistics output){
 return TranslateRangersExceptions([&]() -> std::int32_t {
  try {
 auto& state=Current();if(!state.callbacks || !state.services)throw std::logic_error("native Robot Run before Initialize");
 if(state.running)throw std::logic_error("recursive native Robot interface Run");
#ifdef __SWITCH__
 if(state.caller && (!state.caller->BattleActive() || state.caller->WindowOwned()))
  throw std::logic_error("native Robot Run requires the original FRun caller window handoff");
#endif
 const auto supported=Support();if(supported!=SUPE_OK)throw platform3g::Unsupported("native Robot Run renderer support code "+std::to_string(supported));
 state.running=true;struct Running{bool& value;~Running(){value=false;}} running{state.running};
#ifdef __SWITCH__
 // The scope records both successful returns and unwinding after an error.
 struct MemorySample {
  static void Log(const char* phase) noexcept {
   u64 used = 0, total = 0;
   const auto used_result = svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
   const auto total_result = svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
   std::fprintf(stderr, "[MATRIX_MEMORY] phase=%s used_bytes=%llu total_bytes=%llu used_result=%u total_result=%u\n",
       phase, static_cast<unsigned long long>(used), static_cast<unsigned long long>(total),
       unsigned(used_result), unsigned(total_result));
  }
  MemorySample(){ Log("before_battle"); }
  ~MemorySample(){ Log("after_battle"); }
 } memory_sample;
#endif
 return state.run->Entry()(module,window,map,settings,language,start,win,loss,planet,output);
  } catch(const Base::CException& error) {
   // MatrixGame's own exception hierarchy does not derive from std::exception.
   // The native stack has unwound; preserve its diagnostic for the original
   // Robot/Gov Pascal handlers so they can restore the campaign snapshot.
   const auto message=utils::from_wstring(error.Info());
   pas::raise(pas::make_exception<pas::Exception>(pas::AnsiString(message.c_str())));
  }
 });
}
}
