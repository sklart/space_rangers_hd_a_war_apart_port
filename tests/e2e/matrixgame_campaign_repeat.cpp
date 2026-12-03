#include "rangers_caller_presentation.hpp"
// Real owning Rangers services and actual PC HAL; deterministic input/clock only.
#include "init_runtime.hpp"
#include "native_rangers_run.hpp"
#include "native_rangers_interface.hpp"
#include "native_rangers_support.hpp"
#include "rangers_host_callbacks.hpp"
#include "MatrixSide.hpp"
#include "MatrixRobot.hpp"
#include "StringConstants.hpp"
#include "engine_callbacks.hpp"
#include "units/Robot.hpp"
#include "types/aGalaxy.hpp"
#include "types/aGalaxyStruct.hpp"
#include "units/aGalaxy.hpp"
#include <algorithm>
#include <array>
#include <set>
#include <cwchar>
void CheckOriginalFlameCookie(CMatrixMapStatic*);
#include "MatrixGame.h"
#include "MatrixConfig.hpp"
#include "MatrixMap.hpp"
#include "MatrixFormGame.hpp"
#include "skin_callbacks.hpp"
#include "platform_win32.hpp"
#include "offscreen_backend.hpp"
#include "resource_paths.hpp"
#include "native_rangers_services.hpp"
#include "native_diagnostic_journal.hpp"
#include "native_form_backend.hpp"
#include "native_loop.hpp"
#include "native_input_engine.hpp"
#include "native_battle_pad.hpp"
#include "native_touch_gesture.hpp"
#include "native_ui_target.hpp"
#include "robot_turn_sensitivity.hpp"
#include "applet_engine_events.hpp"
#include "rangers_host_session.hpp"
#include "engine_callbacks.hpp"
#include "runtime_support.hpp"
#include "units/GR_Main.hpp"
#include "units/EC_HsFile.hpp"
#include "ec_file_adapter.hpp"
#include "hosted_map_build.hpp"
#include "CException.hpp"
#include "input.hpp"
#include <cassert>
#include <cstdio>
#include <codecvt>
#include <filesystem>
#include <locale>
#include "MatrixObjectBuilding.hpp"
#include "Interface/CInterface.h"
#include "Interface/CCounter.h"
#include "Logic/MatrixAIGroup.h"
#include "Cache.hpp"
#include "rangers_audio_bridge.hpp"
#include "buffer_resources.hpp"
#include <cstdlib>
#ifdef _WIN32
#include "hostview/matrixgame_interactive.hpp"
std::array<std::size_t,4> ReadReferenceProcessResources();
std::array<std::size_t,4> ReadReferenceHeapResources();
#endif
using namespace srhd_awa::matrixgame;
void DrawOriginalWindowsFrame(void (*)());
void CaptureHostViewBattleFrame();

namespace {
std::wstring matrix_root,output_root;
void HostClean(){assert(!EngineCallbacks::Bound() && !GR_Main::MainDataConfig && !GR_Main::CacheDataRoot && !GR_Main::SoundManager && !GR_Main::MusicManager && !GR_Main::GlobalCache && !EC_HsFile::PackageCollection && !g_RangersInterface);}
void MatrixClean(){assert(!g_MatrixMap && !g_MatrixHeap && !g_MatrixData && !g_Cache && !g_CacheHeap && !g_Render && !g_LoadProgress && !BorrowedSkinLeaseCount() && !InspectNativeDrawSink() && !resource_paths::Bound() && !g_FormCur && !g_FormFirst && !g_FormLast);}

int BattleRunCount(){
 const char* configured=std::getenv("SRHD_TEST_BATTLE_COUNT");
 if(!configured)return 2;
 if(configured[0]<'2' || configured[0]>'5' || configured[1]!='\0')
  throw std::runtime_error("SRHD_TEST_BATTLE_COUNT must be between 2 and 5");
 return configured[0]-'0';
}

#ifdef _WIN32
void RecordBattleResources(const char* phase,int battle,platform3g::Device& device){
 const auto [working_set_kib,private_kib,handles,threads]=ReadReferenceProcessResources();
 const bool inspect_heaps=std::getenv("SRHD_TEST_WINDOWS_HEAPS")!=nullptr;
 const auto [heap_busy_kib,heap_committed_kib,heaps_observed,heaps_unavailable]=
     inspect_heaps ? ReadReferenceHeapResources() : std::array<std::size_t,4>{};
 std::size_t cache_entries=0,loaded_textures=0;
 if(g_Cache){
  cache_entries=g_Cache->_data.size();
  for(auto* item:g_Cache->_data){
   if((item->m_Type==CacheClass::Texture || item->m_Type==CacheClass::TextureManaged) && item->IsLoaded())++loaded_textures;
  }
 }
 const auto audio=srhd_awa::platform::rangers_audio::InspectResources();
 const auto* staging=buffers::BoundContext();
 const auto* galaxy=aGalaxy::Galaxy;
 std::printf("BATTLE_RESOURCES {\"phase\":\"%s\",\"battle\":%d,\"working_set_kib\":%zu,\"private_kib\":%zu,"
             "\"process_handles\":%zu,\"threads\":%zu,\"cache_entries\":%zu,\"loaded_cache_textures\":%zu,"
             "\"skin_leases\":%zu,\"device_state_leases\":%zu,\"audio_device_open\":%u,\"prepared_effects\":%zu,"
             "\"active_voices\":%zu,\"audio_streams\":%zu,\"playing_streams\":%zu,\"staging_buffer_bytes\":%zu,"
             "\"campaign_planets\":%d,\"campaign_rangers\":%d,\"campaign_scripts\":%d",
             phase,battle,working_set_kib,private_kib,handles,threads,
             cache_entries,loaded_textures,BorrowedSkinLeaseCount(),device.OutstandingStateLeases(),
             unsigned(audio.device_open),audio.prepared_effects,audio.active_voices,audio.streams,audio.playing_streams,
             staging ? staging->AllocatedBytes() : std::size_t{},galaxy ? pas::list_count(galaxy->Planets) : 0,
             galaxy ? pas::list_count(galaxy->Rangers) : 0,galaxy ? pas::list_count(galaxy->Scripts) : 0);
 if(inspect_heaps){
  std::printf(",\"windows_heap_busy_kib\":%zu,\"windows_heap_region_committed_kib\":%zu,"
              "\"windows_heaps_observed\":%zu,\"windows_heaps_unavailable\":%zu",
              heap_busy_kib,heap_committed_kib,heaps_observed,heaps_unavailable);
 }
 std::puts("}");
 std::fflush(stdout);
}
#endif
// Semantic player commands only. Constructors, prices, resource debits,
// production queues, pathfinding, capture and combat stay in original code.
unsigned campaign_build_commands{};
unsigned campaign_order_polls{};
bool campaign_design_selected{};
int campaign_last_squad_time=-30000;
void CampaignPlayerCommands(){
 auto* side=g_MatrixMap->GetPlayerSide();assert(side && side->m_Constructor && side->m_ConstructPanel && g_IFaceList && g_IFaceList->m_RCountControl);
 std::set<int> groups;int queued=0;
 for(auto* p=CMatrixMapStatic::GetFirstLogic();p;p=p->GetNextLogic()){
  if(p->GetSide()!=PLAYER_SIDE)continue;
  if(p->IsLiveRobot() && !p->AsRobot()->GetBase()){
   auto* robot=p->AsRobot();int group=robot->GetGroupLogic();
   // RobotToLogicGroup always allocates a new group and clears its order/path.
   // Existing groups must survive economy polling and resource waits.
   if(group<0 || group>=MAX_LOGIC_GROUP)group=side->RobotToLogicGroup(robot);
   assert(robot->GetGroupLogic()==group);groups.insert(group);
  }
  if(p->IsLiveBuilding() && p->IsBase())queued+=p->AsBuilding()->m_BS.GetItemsCnt();
 }
 // Expand through the original auto-capture command. Polling is independent
 // of the economy so newly built groups also get orders during resource waits.
 if(campaign_order_polls++%4==0){
#if MATRIXGAME_CAMPAIGN_SQUAD
  // Ordinary selection supports at most nine robots. Re-select only to join
  // reinforcements, at most once per 30 seconds, preserving active routes.
  std::vector<CMatrixRobotAI*> selected;
  for(auto* p=CMatrixMapStatic::GetFirstLogic();p && selected.size()<9;p=p->GetNextLogic())
   if(p->GetSide()==PLAYER_SIDE && p->IsLiveRobot() && !p->AsRobot()->GetBase())selected.push_back(p->AsRobot());
  bool joined=true;for(auto* robot:selected)if(robot->GetGroupLogic()!=selected.front()->GetGroupLogic())joined=false;
  if(!selected.empty() && !joined && g_MatrixMap->GetTime()-campaign_last_squad_time>=30000){
   auto* selection=side->GetCurSelGroup();assert(selection);selection->RemoveAll();
   for(auto* robot:selected)selection->AddObject(robot,-4);
   side->CreateGroupFromCurrent();side->Select(selected.size()>1?GROUP:ROBOT,nullptr);
   const int group=side->SelGroupToLogicGroup();assert(group>=0 && group<MAX_LOGIC_GROUP);
   for(auto* robot:selected)assert(robot->GetGroupLogic()==group);
   campaign_last_squad_time=g_MatrixMap->GetTime();
   groups.clear();for(auto* p=CMatrixMapStatic::GetFirstLogic();p;p=p->GetNextLogic())if(p->GetSide()==PLAYER_SIDE && p->IsLiveRobot() && !p->AsRobot()->GetBase())groups.insert(p->AsRobot()->GetGroupLogic());
   std::printf("CAMPAIGN_SQUAD original_selection_and_SelGroupToLogicGroup=PASS robots=%zu group=%d map_time=%d\n",selected.size(),group,g_MatrixMap->GetTime());
  }
#endif
  for(int group:groups){assert(group>=0 && group<MAX_LOGIC_GROUP);if(side->m_PlayerGroup[group].Order()!=mpo_AutoCapture)side->PGOrderAutoCapture(group);}
 }
 for(auto* p=CMatrixMapStatic::GetFirstLogic();p;p=p->GetNextLogic()){
  if(p->GetSide()!=PLAYER_SIDE || !p->IsLiveBuilding() || !p->IsBase())continue;
  auto* base=p->AsBuilding();if(base->m_BS.GetItemsCnt()>=6 || side->GetRobotsCnt()+queued>=side->GetMaxSideRobots())continue;
  auto* constructor=side->m_Constructor;constructor->SetBase(base);constructor->OperateCurrentConstruction();
#if MATRIXGAME_CAMPAIGN_HEAVY_DESIGN
  if(!campaign_design_selected){
   // The same public design operation used by CIFaceMenu::CreateItem.
   // No unit is spawned here: RemoteBuild below still charges its real price.
   constructor->SuperDjeans(MRT_CHASSIS,RUK_CHASSIS_TRACK,0);
   constructor->SuperDjeans(MRT_ARMOR,RUK_ARMOR_FULLSTACK,0);
   const auto& layout=g_MatrixMap->m_RobotWeaponMatrix[RUK_ARMOR_FULLSTACK-1];
   assert(layout.common>0 && layout.common<=4);
   for(int slot=0;slot<layout.common;++slot)constructor->SuperDjeans(MRT_WEAPON,RUK_WEAPON_LASER,slot);
   constructor->SuperDjeans(MRT_HEAD,RUK_HEAD_DYNAMO,0);
   campaign_design_selected=true;
   std::printf("CAMPAIGN_PLAYER original_SuperDjeans=PASS track_fullstack_laser_dynamo=PASS common_pilons=%d\n",layout.common);
  }
#endif
  int price[MAX_RESOURCES]{};constructor->GetConstructionPrice(price);int total=0;for(int r=0;r<MAX_RESOURCES;++r){assert(price[r]>=0);total+=price[r];}
  if(!total || !side->IsEnoughResources(price))continue;
  g_IFaceList->m_RCountControl->Reset();assert(g_IFaceList->m_RCountControl->GetCounter()==1);
  int before[MAX_RESOURCES]{};for(int r=0;r<MAX_RESOURCES;++r)before[r]=side->GetResourcesAmount(static_cast<ERes>(r));
  const auto count=base->m_BS.GetItemsCnt();constructor->RemoteBuild(nullptr);
  assert(base->m_BS.GetItemsCnt()==count+1);
  for(int r=0;r<MAX_RESOURCES;++r)assert(side->GetResourcesAmount(static_cast<ERes>(r))==before[r]-price[r]);
  ++queued;++campaign_build_commands;
  std::printf("CAMPAIGN_PLAYER original_RemoteBuild=PASS resource_debit_exact=PASS commands=%u map_time=%d\n",campaign_build_commands,g_MatrixMap->GetTime());
 }
}

struct Driver final:native_loop::Backend {
#ifdef _WIN32
 platform3g::Device* measured_device{};
 int measured_battle{};
#endif
 native_input::EngineSink input;platform3g::AppletEngineEvents events;
 native_input::Router pad{input};
 native_input::BattlePadContextGate pad_gate;
 static constexpr std::uint64_t PadAccept=1, PadMenu=2, PadRobot=4, PadFire=8,
                                PadOrder=16, PadAddSelection=32, PadCancelOrder=64, PadNextRobot=128;
 unsigned pumps{},draws{};float camera_x{},camera_y{};int start_time{};
 void Key(std::uint8_t key){input.Key(true,key);input.Key(false,key);}
 auto PadContext()const{
  return native_input::ResolveBattlePadContext(native_input::CurrentUiTarget()!=nullptr,g_MatrixMap,
      g_MatrixMap->GetPlayerSide()->IsRobotMode());
 }
 void Pad(std::uint64_t held,native_input::StickPoint right={},native_input::StickPoint left={}){
  namespace turn=srhd_awa::platform::robot_turn;
  const auto context=PadContext();
  const bool direct=context==native_input::BattlePadContext::DirectRobot;
  const bool left_displaced=srhd_awa::platform::stick_axis::OutsideDeadzone(left.x,left.y,native_input::PointerDeadzone);
  const bool right_displaced=native_input::RobotAimDisplaced(right);
  const auto accepted=pad_gate.Filter(context,held,left_displaced,right_displaced);
  const auto left_stick=accepted.left_allowed?left:native_input::StickPoint{};
  const auto sticks=native_input::MapBattleSticks(left_stick,accepted.right_allowed?right:native_input::StickPoint{},direct);
  turn::axis=direct?turn::TurnFraction(left_stick.x,srhd_awa::platform::controller_profiles::RobotTurnSensitivity()):0.f;
  auto sample=native_input::MapBattlePad(
      {.a=bool(accepted.buttons&PadAccept),.b=bool(accepted.buttons&PadOrder),
       .x=bool(accepted.buttons&PadRobot),.y=bool(accepted.buttons&PadCancelOrder),
       .plus=bool(accepted.buttons&PadMenu),.minus=bool(accepted.buttons&PadNextRobot),
       .zl=bool(accepted.buttons&PadAddSelection),.zr=bool(accepted.buttons&PadFire)},sticks,context,g_Config);
  if(direct){
   const auto motion=native_input::RobotAimMotion(sticks.pointer,25.f,srhd_awa::platform::controller_profiles::RobotAimSensitivity());
   aim_x+=motion.x;aim_y+=motion.y;
   sample.point=motion.x!=0.f || motion.y!=0.f;sample.x=int(aim_x);sample.y=int(aim_y);
  }
  const auto now=(pumps+extra_ticks)*25;
  pad.Feed(native_input::Source::Pad,sample,now);
  if(pad_gate.Rebase(PadContext(),held,left_displaced,right_displaced)){
   pad.Feed(native_input::Source::Pad,{},now);
   turn::axis=0.f;
  }
 }
 void PadPulse(std::uint64_t held){Pad(held);Pad(0);}

 unsigned extra_ticks{},issued_groups{},warming{};int natural_outcome{};SRobotGameState expected{};
 float aim_x{},aim_y{};
 bool robot_pad_verified{}, strategy_pad_verified{}, attack_pad_verified{};
 void VerifyRobotPad(){
  auto* side=g_MatrixMap->GetPlayerSide();
  CMatrixMapStatic* object=nullptr;
  for(auto* candidate=CMatrixMapStatic::GetFirstLogic();candidate;candidate=candidate->GetNextLogic()){
   if(!candidate->IsLiveRobot() || candidate->GetSide()!=PLAYER_SIDE || candidate->AsRobot()->GetBase())continue;
   for(int slot=0;slot<MAX_WEAPON_CNT;++slot){
    const auto& weapon=candidate->AsRobot()->GetWeapon(slot);
    if(weapon.IsEffectPresent() && weapon.GetWeaponType()==WEAPON_LASER){object=candidate;break;}
   }
   if(object)break;
  }
  if(!object)return;
  auto* robot=object->AsRobot();
  // Use one existing robot produced by the real campaign constructor.
  auto* selection=side->GetCurSelGroup();
  selection->RemoveAll();selection->AddObject(object,-4);
  side->SetCurGroup(side->CreateGroupFromCurrent());side->Select(ROBOT,nullptr);
  assert(side->GetCurGroup() && side->m_CurrSel==ROBOT_SELECTED);
  Pad(0);
  Pad(PadRobot|PadFire,{17000,0},{18000,26000});
  assert(side->IsRobotMode() && side->GetArcadedObject()==object);
  Pad(PadRobot|PadFire,{17000,0},{18000,26000});
  assert(!Input::isKeyPressed(KA_FIRE) && !Input::isKeyPressed(KA_UNIT_FORWARD));
  Pad(0);
  for(unsigned step=0;step<18;++step)g_FormCur->Takt(25);
  aim_x=float(g_ScreenX)/2.f;aim_y=float(g_ScreenY)/2.f;
  pad.Warp(int(aim_x),int(aim_y));
  g_FormCur->Takt(25);
  Draw(*g_FormCur);
  const auto cursor=g_MatrixMap->m_Cursor.GetPos();
  const auto forward=robot->m_Forward;
  const auto aim=g_MatrixMap->m_TraceStopPos;
  const auto x=robot->m_PosX,y=robot->m_PosY;
  bool fired=false, fire_order=false;
  int peak_heat=0;
  std::array<int,MAX_WEAPON_CNT> previous_heat{};
  for(int i=0;i<MAX_WEAPON_CNT;++i)previous_heat[i]=robot->GetWeapon(i).m_Heat;
  // The robot consumes IsFireWas in its own tick. A heat increase is the
  // resulting state recorded by the engine when the weapon actually fires.
  const auto observe_fire=[&]{
   for(int i=0;i<MAX_WEAPON_CNT;++i){
    const auto& weapon=robot->GetWeapon(i);
    if(!weapon.IsEffectPresent())continue;
    fired|=weapon.m_Heat>previous_heat[i];
    peak_heat=std::max(peak_heat,weapon.m_Heat);
    previous_heat[i]=weapon.m_Heat;
   }
  };
  for(unsigned step=0;step<32;++step){
   Pad(PadFire,{17000,0},{18000,26000});
   assert(Input::isKeyPressed(KA_UNIT_FORWARD) && Input::isKeyPressed(KA_FIRE));
   assert(!Input::isKeyPressed(KA_SCROLL_RIGHT));
   Draw(*g_FormCur);
   g_FormCur->Takt(25);
   assert(side->GetArcadedObject()==object && object->IsLiveRobot());
   fire_order|=robot->FindOrderLikeThat(ROT_FIRE);
   observe_fire();
  }
  const auto moved_cursor=g_MatrixMap->m_Cursor.GetPos();
  const auto moved_aim=g_MatrixMap->m_TraceStopPos;
  assert(moved_cursor.x>cursor.x && (moved_aim.x!=aim.x || moved_aim.y!=aim.y || moved_aim.z!=aim.z));
  assert(robot->m_PosX!=x || robot->m_PosY!=y);
  assert(robot->m_Forward.x!=forward.x || robot->m_Forward.y!=forward.y);
  assert(fire_order);
  // Place the reticle in the weapon's firing arc for the projectile check.
  // The earlier right-stick check moved it across the field while turning.
  if(!fired){
   auto aim_point=robot->GetGeoCenter()+robot->m_Forward*150.f;
   aim_point.z=g_MatrixMap->GetZInterpolatedLand(aim_point.x,aim_point.y);
   D3DXMATRIX world;
   D3DXMatrixIdentity(&world);
   const auto projected=g_MatrixMap->m_Camera.Project(aim_point,world);
   assert(projected.x>0 && projected.x<g_ScreenX && projected.y>0 && projected.y<g_ScreenY);
   aim_x=projected.x;aim_y=projected.y;pad.Warp(int(aim_x),int(aim_y));
   for(unsigned step=0;step<80 && !fired;++step){
    Pad(PadFire,{},{0,26000});
    Draw(*g_FormCur);g_FormCur->Takt(25);
    assert(side->GetArcadedObject()==object && object->IsLiveRobot());
    observe_fire();
   }
  }
  std::printf("BATTLE_PAD robot=%zu position_delta=%.3f,%.3f heading_delta=%.4f,%.4f cursor_delta=%d,%d aim_delta=%.3f,%.3f fire_order=%d fired=%d heat_peak=%d\n",
      robot->UID, robot->m_PosX-x, robot->m_PosY-y, robot->m_Forward.x-forward.x, robot->m_Forward.y-forward.y,
      moved_cursor.x-cursor.x,moved_cursor.y-cursor.y,moved_aim.x-aim.x,moved_aim.y-aim.y,fire_order,fired,peak_heat);
  std::fflush(stdout);
  assert(fired);
  Pad(0);g_FormCur->Takt(25);
  assert(!Input::isKeyPressed(KA_FIRE) && !robot->FindOrderLikeThat(ROT_FIRE));
  PadPulse(PadRobot);assert(!side->IsArcadeMode() && !side->GetArcadedObject());
  robot_pad_verified=true;
  std::puts("BATTLE_PAD direct_robot_movement_turn_aim_fire_and_exit=PASS");
 }
 bool PointAtWorld(int x,int y,CMatrixMapStatic* target){
  if(x<=0 || x>=g_ScreenX || y<=0 || y>=g_ScreenY)return false;
  pad.Warp(x,y);
  g_IFaceList->LogicTakt(0);
  Draw(*g_FormCur);
  return g_IFaceList->m_InFocus==UNKNOWN && g_MatrixMap->m_TraceStopObj==target;
 }
 void CenterCamera(const D3DXVECTOR3& position){
  g_MatrixMap->m_Camera.SetXYStrategy({position.x,position.y});
  g_MatrixMap->m_Camera.Takt(25);
  Draw(*g_FormCur);
 }
 bool PointAtObject(CMatrixMapStatic* object){
  auto& camera=g_MatrixMap->m_Camera;
  D3DXMATRIX world;
  D3DXMatrixIdentity(&world);
  const auto point=camera.Project(object->GetGeoCenter(),world);
  const auto origin=camera.GetFrustumCenter();
  for(int dy:{0,-5,5,-10,10,-20,20}){
   for(int dx:{0,-5,5,-10,10,-20,20}){
    const int x=int(point.x)+dx,y=int(point.y)+dy;
    if(x<=0 || x>=g_ScreenX || y<=0 || y>=g_ScreenY)continue;
    D3DXVECTOR3 direction,hit;
    camera.CalcPickVector(CPoint(x,y),direction);
    if(g_MatrixMap->Trace(&hit,origin,origin+direction*10000.f,TRACE_ALL,nullptr)==object &&
       PointAtWorld(x,y,object))return true;
   }
  }
  return false;
 }
 bool PointAtControl(std::wstring_view name){
  g_IFaceList->LogicTakt(0);
  for(auto* iface=g_IFaceList->m_First;iface;iface=iface->m_NextInterface){
   if(!iface->GetAlpha())continue;
   for(auto* element=iface->m_FirstElement;element;element=element->m_NextElement){
    if(!element->GetVisibility() || element->m_strName!=name || element->GetState()==IFACE_DISABLED)continue;
    const auto& geom=element->m_StateImages[element->GetState()].m_Geom;
    const int x=Float2Int((geom[0].p.x+geom[3].p.x)*.5f);
    const int y=Float2Int((geom[0].p.y+geom[3].p.y)*.5f);
    for(int dy:{0,-4,4}){
     for(int dx:{0,-4,4}){
      const CPoint pixel(x+dx,y+dy);
      if(pixel.x<=0 || pixel.x>=g_ScreenX || pixel.y<=0 || pixel.y>=g_ScreenY ||
         !element->ElementCatch(pixel) || !element->ElementAlpha(pixel))continue;
      pad.Warp(pixel.x,pixel.y);
      g_IFaceList->LogicTakt(0);
      if(g_MatrixMap->m_Cursor.GetPos()==pixel && g_IFaceList->m_InFocus==INTERFACE &&
         g_IFaceList->m_FocusedInterface==iface &&
         (element->m_Type!=IFACE_PUSH_BUTTON || element->GetState()==IFACE_FOCUSED))return true;
     }
    }
   }
  }
  std::fprintf(stderr,"BATTLE_PAD UI control unreachable: %ls\n",std::wstring(name).c_str());
  return false;
 }
 void VerifyTurretPad(){
  auto* side=g_MatrixMap->GetPlayerSide();
  CMatrixBuilding* target=nullptr;
  CPoint places[MAX_PLACES];
  for(auto* candidate=CMatrixMapStatic::GetFirstLogic();candidate;candidate=candidate->GetNextLogic()){
   if(!candidate->IsLiveBuilding() || candidate->GetSide()!=PLAYER_SIDE)continue;
   auto& owned=*candidate->AsBuilding();
   const int free=owned.GetPlacesForTurrets(places);
   std::printf("BATTLE_TURRET owned_building base=%d free=%d placed=%d capacity=%d\n",
               candidate->IsBase(),free,owned.m_TurretsHave,int(owned.m_TurretsMax));
   if(!target && free>0 && !owned.HaveMaxTurrets() && !owned.m_BS.IsMaxItems())target=&owned;
  }
  std::fflush(stdout);
  assert(target);
  auto& building=*target;
  const int count=building.GetPlacesForTurrets(places);
  CenterCamera(building.GetGeoCenter());
  assert(PointAtObject(&building));
  PadPulse(PadAccept);
  assert(side->m_ActiveObject==&building);
  assert(side->IsEnoughResources(g_Config.m_CannonsProps[0].m_Resources));
  assert(PointAtControl(IF_BUILD_CA));
  PadPulse(PadAccept);
  assert(PointAtControl(IF_BUILD_TUR1));
  PadPulse(PadAccept);
  assert(side->m_CurrentAction==BUILDING_TURRET && side->m_CannonForBuild.m_ParentBuilding==&building);
  D3DXMATRIX world;
  D3DXMatrixIdentity(&world);
  for(int index=0;index<count && !side->m_CannonForBuild.m_CanBuildFlag;++index){
   const float x=places[index].x*GLOBAL_SCALE_MOVE,y=places[index].y*GLOBAL_SCALE_MOVE;
   const auto pixel=g_MatrixMap->m_Camera.Project({x,y,g_MatrixMap->GetZInterpolatedLand(x,y)},world);
   if(pixel.x<=0 || pixel.x>=g_ScreenX || pixel.y<=0 || pixel.y>=g_ScreenY)continue;
   pad.Warp(int(pixel.x),int(pixel.y));
   g_IFaceList->LogicTakt(0);
   if(g_IFaceList->m_InFocus!=UNKNOWN)continue;
   Draw(*g_FormCur);
   g_FormCur->Takt(25);
  }
  assert(side->m_CannonForBuild.m_CanBuildFlag && g_IFaceList->m_InFocus==UNKNOWN);
  const int turrets=building.m_TurretsHave,queued=building.m_BS.GetItemsCnt();
  int resources[MAX_RESOURCES]{};
  for(int r=0;r<MAX_RESOURCES;++r)resources[r]=side->GetResourcesAmount(static_cast<ERes>(r));
  PadPulse(PadAccept);
  assert(side->m_CurrentAction!=BUILDING_TURRET && !side->m_CannonForBuild.m_Cannon);
  assert(building.m_TurretsHave==turrets+1 && building.m_BS.GetItemsCnt()==queued+1);
  for(int r=0;r<MAX_RESOURCES;++r)
   assert(side->GetResourcesAmount(static_cast<ERes>(r))==resources[r]-g_Config.m_CannonsProps[0].m_Resources[r]);
  std::printf("BATTLE_PAD turret_placement_and_cost=PASS queue=%d->%d turrets=%d->%d\n",
              queued,queued+1,turrets,turrets+1);
 }
 void VerifyConstructionPad(){
  auto* side=g_MatrixMap->GetPlayerSide();
  auto* object=CMatrixMapStatic::GetFirstLogic();
  while(object && !(object->IsLiveBuilding() && object->IsBase() && object->GetSide()==PLAYER_SIDE))
   object=object->GetNextLogic();
  assert(object);
  const auto saved_camera=g_MatrixMap->m_Camera.GetXYStrategy();
  CenterCamera(object->GetGeoCenter());
  assert(PointAtObject(object));
  const auto base_pixel=g_MatrixMap->m_Cursor.GetPos();
  assert(PointAtControl(IF_MAP_PANEL));
  Draw(*g_FormCur);
  assert(g_IFaceList->m_InFocus==INTERFACE && g_MatrixMap->m_TraceStopObj!=object);
  native_input::DispatchBattleTap(pad,base_pixel.x,base_pixel.y,(pumps+extra_ticks)*25);
  assert(side->m_CurrSel==BASE_SELECTED && side->m_ActiveObject==object);
  std::puts("BATTLE_TOUCH base_tap_after_ui_focus=PASS");
  assert(PointAtControl(IF_BUILD_RO));
  PadPulse(PadAccept);
  assert(side->m_ConstructPanel->IsActive() && g_MatrixMap->IsPaused());
  const auto before=object->AsBuilding()->m_BS.GetItemsCnt();
  const auto count=g_IFaceList->m_RCountControl->GetCounter();
  assert(count==1);
  int cost[MAX_RESOURCES]{},resources[MAX_RESOURCES]{};
  side->m_Constructor->GetConstructionPrice(cost);
  assert(std::any_of(std::begin(cost),std::end(cost),[](int amount){return amount>0;}));
  for(int r=0;r<MAX_RESOURCES;++r)resources[r]=side->GetResourcesAmount(static_cast<ERes>(r));
  assert(PointAtControl(IF_BASE_CONST_BUILD));
  PadPulse(PadAccept);
  assert(!side->m_ConstructPanel->IsActive() && !g_MatrixMap->IsPaused());
  assert(object->AsBuilding()->m_BS.GetItemsCnt()==before+count);
  for(int r=0;r<MAX_RESOURCES;++r)assert(side->GetResourcesAmount(static_cast<ERes>(r))==resources[r]-cost[r]);
  if(std::getenv("SRHD_TEST_TURRET_PLACEMENT"))VerifyTurretPad();
  g_MatrixMap->m_Camera.SetXYStrategy(saved_camera);
  std::printf("BATTLE_PAD base_selection_and_construction=PASS queue=%d->%d cost=%d,%d,%d,%d\n",
              before,before+count,cost[0],cost[1],cost[2],cost[3]);
 }
 void VerifyMinimapPad(const std::array<CMatrixRobotAI*,2>& robots){
  auto& minimap=g_MatrixMap->m_Minimap;
  const auto scale=minimap.GetScale();
  assert(PointAtControl(IF_MAP_ZOOM_IN));
  PadPulse(PadAccept);
  minimap.PauseTakt(1000);
  const auto enlarged=minimap.GetScale();
  assert(enlarged>scale);
  assert(PointAtControl(IF_MAP_ZOOM_OUT));
  PadPulse(PadAccept);
  minimap.PauseTakt(1000);
  assert(minimap.GetScale()<enlarged);
  minimap.SetOutParams(scale);
  minimap.PauseTakt(1000);

  assert(PointAtControl(IF_MAP_PANEL));
  const auto minimap_pixel=g_MatrixMap->m_Cursor.GetPos();
  D3DXVECTOR2 target;
  assert(minimap.CalcMinimap2World(target));
  auto& camera=g_MatrixMap->m_Camera;
  const auto before=camera.GetXYStrategy();
  assert(before.x!=target.x || before.y!=target.y);
  Pad(PadAccept);
  g_IFaceList->LogicTakt(0);
  Pad(0);
  assert(camera.GetXYStrategy().x==target.x && camera.GetXYStrategy().y==target.y);

  pad.Warp(minimap_pixel.x+12,minimap_pixel.y);
  assert(minimap.CalcMinimap2World(target));
  camera.SetXYStrategy(before);
  pad.Warp(g_ScreenX/2,g_ScreenY/2);
  g_IFaceList->LogicTakt(0);
  assert(g_IFaceList->m_InFocus==UNKNOWN);
  native_input::DispatchBattleTap(pad,minimap_pixel.x+12,minimap_pixel.y,(pumps+extra_ticks)*25);
  assert(camera.GetXYStrategy().x==target.x && camera.GetXYStrategy().y==target.y);
  std::puts("BATTLE_TOUCH minimap_tap_without_intermediate_tick=PASS");

  PadPulse(PadOrder);
  const int group=robots[0]->GetGroupLogic();
  assert(group>=0 && group<MAX_LOGIC_GROUP && group==robots[1]->GetGroupLogic());
  const auto& order=g_MatrixMap->GetPlayerSide()->m_PlayerGroup[group];
  assert(order.Order()==mpo_MoveTo && order.m_RobotCnt==2);
  assert(order.m_To.x==Float2Int(target.x/GLOBAL_SCALE_MOVE)-ROBOT_MOVECELLS_PER_SIZE/2);
  assert(order.m_To.y==Float2Int(target.y/GLOBAL_SCALE_MOVE)-ROBOT_MOVECELLS_PER_SIZE/2);
  std::printf("BATTLE_PAD minimap_zoom_camera_and_move_order=PASS destination=%d,%d\n",order.m_To.x,order.m_To.y);
 }
 void VerifyStrategyPad(){
  std::array<CMatrixRobotAI*,2> robots{};
  std::size_t count=0;
  for(auto* object=CMatrixMapStatic::GetFirstLogic();object && count<robots.size();object=object->GetNextLogic())
   if(object->IsLiveRobot() && object->GetSide()==PLAYER_SIDE && !object->AsRobot()->GetBase())
    robots[count++]=object->AsRobot();
  if(count!=robots.size())return;

  auto* side=g_MatrixMap->GetPlayerSide();
  const auto saved_camera=g_MatrixMap->m_Camera.GetXYStrategy();
  const auto center=(robots[0]->GetGeoCenter()+robots[1]->GetGeoCenter())*.5f;
  CenterCamera(center);
  if(!PointAtObject(robots[1]) || !PointAtObject(robots[0])){
   g_MatrixMap->m_Camera.SetXYStrategy(saved_camera);
   return;
  }
  PadPulse(PadAccept);
  auto* selected=side->GetCurGroup();
  assert(selected && selected->GetRobotsCnt()==1 && selected->FindObject(robots[0]));
  assert(PointAtObject(robots[1]));
  Pad(PadAddSelection|PadAccept);
  Pad(PadAddSelection);
  Pad(0);
  selected=side->GetCurGroup();
  assert(selected && selected->GetRobotsCnt()==2 && selected->FindObject(robots[0]) && selected->FindObject(robots[1]));

  bool ground=false;
  for(int dx:{100,-100,175,-175}){
   if(PointAtWorld(g_ScreenX/2+dx,g_ScreenY/2,TRACE_STOP_LANDSCAPE)){ground=true;break;}
  }
  assert(ground);
  const auto target=g_MatrixMap->m_TraceStopPos;
  PadPulse(PadOrder);
  const auto group=robots[0]->GetGroupLogic();
  assert(group>=0 && group<MAX_LOGIC_GROUP && group==robots[1]->GetGroupLogic());
  const auto& order=side->m_PlayerGroup[group];
  assert(order.Order()==mpo_MoveTo && order.m_Obj==nullptr && order.m_RobotCnt==2);
  assert(order.m_To.x==Float2Int(target.x/GLOBAL_SCALE_MOVE)-ROBOT_MOVECELLS_PER_SIZE/2);
  assert(order.m_To.y==Float2Int(target.y/GLOBAL_SCALE_MOVE)-ROBOT_MOVECELLS_PER_SIZE/2);
  std::printf("BATTLE_PAD squad_selection_and_move_order=PASS group=%d robots=%d world=%.1f,%.1f destination=%d,%d\n",
              group,order.m_RobotCnt,target.x,target.y,order.m_To.x,order.m_To.y);

  // Open the pending order through the original keyboard handler. Y travels
  // through the gamepad path, and the existing move order must survive.
  Key(g_Config.m_KeyActions[KA_ORDER_MOVE]);
  assert(IS_PREORDERING && FLAG(g_IFaceList->m_IfListFlags,PREORDER_MOVE));
  PadPulse(PadCancelOrder);
  assert(!IS_PREORDERING && order.Order()==mpo_MoveTo);
  std::puts("BATTLE_PAD pending_order_canceled=PASS");
  VerifyMinimapPad(robots);

  const auto selected_robot=[&]{
   auto* current=side->GetCurGroup();
   assert(current && current->GetObjectsCnt()==1 && side->m_CurrSel==ROBOT_SELECTED);
   auto* robot=current->GetObjectByN(0);
   assert(robot && robot->IsLiveRobot() && robot->GetSide()==PLAYER_SIDE);
   const auto pos=robot->GetGeoCenter();
   const auto xy=g_MatrixMap->m_Camera.GetXYStrategy();
   assert(pos.x==xy.x && pos.y==xy.y);
   return robot;
  };
  Pad(PadNextRobot);
  auto* first_robot=selected_robot();
  Pad(PadNextRobot|PadAddSelection);
  assert(selected_robot()==first_robot);
  Pad(0);
  PadPulse(PadNextRobot);
  assert(selected_robot()!=first_robot);
  std::puts("BATTLE_PAD robot_cycle_and_camera_center=PASS");
  g_MatrixMap->m_Camera.SetXYStrategy(saved_camera);
  strategy_pad_verified=true;
 }
 void VerifyAttackPad(){
  auto* side=g_MatrixMap->GetPlayerSide();
  auto* selected=side->GetCurGroup();
  if(!selected || !selected->GetRobotsCnt())return;
  auto* commander=selected->GetObjectByN(0);
  if(!commander || !commander->IsLiveRobot())return;
  const auto saved_camera=g_MatrixMap->m_Camera.GetXYStrategy();
  for(auto* enemy=CMatrixMapStatic::GetFirstLogic();enemy;enemy=enemy->GetNextLogic()){
   if(!enemy->IsLiveRobot() || enemy->GetSide()<=0 || enemy->GetSide()==PLAYER_SIDE || enemy->AsRobot()->GetBase())continue;
   CenterCamera(enemy->GetGeoCenter());
   if(!PointAtObject(enemy))continue;
   const auto enemy_id=enemy->AsRobot()->UID;
   PadPulse(PadOrder);
   const int group=commander->AsRobot()->GetGroupLogic();
   assert(group>=0 && group<MAX_LOGIC_GROUP);
   const auto& attack=side->m_PlayerGroup[group];
   assert(attack.Order()==mpo_Attack && attack.m_Obj==enemy);
   for(auto* member=selected->m_FirstObject;member;member=member->m_NextObject){
    auto* object=member->GetObject();
    if(object->IsLiveRobot())assert(object->AsRobot()->GetGroupLogic()==group);
   }
   std::printf("BATTLE_PAD squad_attack_order=PASS group=%d robots=%d enemy=%zu\n",group,attack.m_RobotCnt,enemy_id);
   attack_pad_verified=true;
   break;
  }
  g_MatrixMap->m_Camera.SetXYStrategy(saved_camera);
 }
 void Issue(){
  std::set<int> groups;
  bool checked_cookie=false;
  for(auto* p=CMatrixMapStatic::GetFirstLogic();p;p=p->GetNextLogic())
   if(p->IsLiveRobot() && p->GetSide()==PLAYER_SIDE && !p->AsRobot()->GetBase()){
    if(!checked_cookie){CheckOriginalFlameCookie(p);checked_cookie=true;}
    groups.insert(g_MatrixMap->GetPlayerSide()->RobotToLogicGroup(p->AsRobot()));
   }
  assert(!groups.empty());
  for(int group:groups){assert(group>=0 && group<MAX_LOGIC_GROUP);g_MatrixMap->GetPlayerSide()->PGOrderAutoAttack(group);}
  issued_groups=unsigned(groups.size());std::printf("COMPLETION_COMMAND original_auto_attack_groups=%u map_time=%d\n",issued_groups,g_MatrixMap->GetTime());
 }
 void Inventory(){
  unsigned player{},hostile{},buildings{},player_bases{};
  for(auto* p=CMatrixMapStatic::GetFirstLogic();p;p=p->GetNextLogic()){
   if(p->IsLiveRobot()){if(p->GetSide()==PLAYER_SIDE)++player;else if(p->GetSide()>0)++hostile;}
   if(p->IsLiveBuilding()){++buildings;if(p->IsBase() && p->GetSide()==PLAYER_SIDE)++player_bases;}
  }
  std::printf("COMPLETION_PROGRESS ticks=%u map_time=%d players=%u hostile_robots=%u buildings=%u player_bases=%u flags=%u\n",extra_ticks,g_MatrixMap->GetTime(),player,hostile,buildings,player_bases,unsigned(g_MatrixMap->m_Flags));std::fflush(stdout);
 }
 bool NaturalExit(){
  const auto* name=g_MatrixMap->m_DialogModeName;if(!name)return false;
  const bool win=std::wcscmp(name,TEMPLATE_DIALOG_WIN)==0,loss=std::wcscmp(name,TEMPLATE_DIALOG_LOOSE)==0;
  if(!win && !loss)throw std::runtime_error("unexpected dialog during bounded mission simulation");
  assert(g_MatrixMap->IsPaused() && robot_pad_verified && strategy_pad_verified && attack_pad_verified);natural_outcome=win?3:2;
  assert(bool(g_MatrixMap->m_Flags&MMFLAG_WIN)==win);
  Inventory();std::printf("COMPLETION_NATURAL_DIALOG state=%d map_time=%d ticks=%u\n",natural_outcome,g_MatrixMap->GetTime(),extra_ticks);
  Pad(0);Pad(PadAccept);assert(g_ExitState==natural_outcome);g_FormCur->Takt(25);
  assert(g_MatrixMap->m_DialogModeName && std::wcscmp(g_MatrixMap->m_DialogModeName,TEMPLATE_DIALOG_STATISTICS)==0);
  Pad(PadAccept);assert(!(g_Flags&GFLAG_EXITLOOP));Pad(0);
  CGame::SaveResult(&expected);PadPulse(PadAccept);assert(g_ExitState==natural_outcome && (g_Flags&GFLAG_EXITLOOP));
  std::puts("BATTLE_PAD outcome_and_statistics_confirmed_without_held_replay=PASS");
  std::puts("COMPLETION natural_win_loss_statistics_original_input_exit=PASS");return true;
 }

 void Pump()override{
  if(g_MatrixMap->m_Flags&MMFLAG_TRANSITION){events.FocusChanged(true);++warming;assert(warming<=200);return;}
  ++pumps;
#ifdef _WIN32
  if(pumps==1 && measured_device)RecordBattleResources("battle_ready",measured_battle,*measured_device);
#endif
  if(pumps>=9){
   if(pumps==9){VerifyConstructionPad();CampaignPlayerCommands();Inventory();}
   for(unsigned i=0;i<200;++i){
    if(NaturalExit())return;
    if(g_MatrixMap->IsPaused())throw std::runtime_error("unexpected pause before mission outcome");
    if(extra_ticks>=120000){Inventory();throw std::runtime_error("natural mission outcome not reached within 3000000 ms extra simulation");}
    if(!robot_pad_verified && extra_ticks%16==0)VerifyRobotPad();
    if(robot_pad_verified && !strategy_pad_verified && extra_ticks%200==0)VerifyStrategyPad();
    if(strategy_pad_verified && !attack_pad_verified && extra_ticks%400==0)VerifyAttackPad();
    if(extra_ticks%200==0)CampaignPlayerCommands();g_FormCur->Takt(25);++extra_ticks;if(extra_ticks%2000==0)Inventory();
   }
   return;
  }

  switch(pumps){
  case 1:events.FocusChanged(true);pad.Extent(g_ScreenX,g_ScreenY);pad.Focus(true);pad.Warp(400,300);Pad(0);assert(g_MatrixMap->IsPaused());start_time=g_MatrixMap->GetTime();break;
  case 2:
   Pad(PadAccept,{26000,0});assert(!g_MatrixMap->IsPaused());Pad(PadAccept,{26000,0});
   assert(!Input::isVKeyPressed(1) && !Input::isKeyPressed(KA_SCROLL_RIGHT));Pad(0);
   std::puts("BATTLE_PAD initial_dialog_confirmed_without_gameplay_click=PASS");break;
  case 3:Key(19);assert(g_MatrixMap->IsPaused());break;
  case 4:Key(19);assert(!g_MatrixMap->IsPaused());break;
  case 5:Pad(PadMenu);assert(g_MatrixMap->IsPaused());Pad(PadMenu);assert(g_MatrixMap->IsPaused());Pad(0);break;
  case 6:PadPulse(PadMenu);assert(!g_MatrixMap->IsPaused());break;
  case 7:{const auto xy=g_MatrixMap->m_Camera.GetXYStrategy();camera_x=xy.x;camera_y=xy.y;Pad(0,{26000,0});assert(Input::isKeyPressed(KA_SCROLL_RIGHT));break;}
  case 8:{
   auto xy=g_MatrixMap->m_Camera.GetXYStrategy();
   for(unsigned step=0;step<5 && xy.x==camera_x && xy.y==camera_y;++step){
    g_FormCur->Takt(25);
    xy=g_MatrixMap->m_Camera.GetXYStrategy();
   }
   assert(xy.x!=camera_x || xy.y!=camera_y);
   Pad(0);assert(!Input::isKeyPressed(KA_SCROLL_RIGHT));
   std::puts("BATTLE_PAD menu_resume_and_right_stick_camera_movement=PASS");break;
  }

  default:assert(pumps<209);assert(!g_MatrixMap->IsPaused());break;
  }
 }
 void Idle()override{throw std::runtime_error("hosted original form unexpectedly inactive");}
 void Draw(CForm& form)override{
#ifdef _WIN32
  if(pumps>=8 && !hostview_frame && std::getenv("SRHD_HOSTVIEW_BATTLE_FRAMES")){
   DrawOriginalWindowsFrame(CaptureHostViewBattleFrame);
   hostview_frame=true;
  }else
#endif
  form.Draw();
  ++draws;
 }
#ifdef _WIN32
 bool hostview_frame{};
#endif
 native_loop::Clock::time_point Now()override{return native_loop::Clock::time_point{}+std::chrono::milliseconds((warming+pumps)*25);}
};
}
void ConfigureHostedRoots(const char* rangers,const char* matrix,const char* output){
 matrix_root=std::filesystem::path(matrix).wstring();output_root=std::filesystem::path(output).wstring();
 const auto user=std::filesystem::path(output)/"rangers-user";std::filesystem::create_directories(user);
 srhd_awa::platform::ec_file::SetGameRoot(rangers);srhd_awa::platform::ec_file::SetUserRoot(user.string());
}
void DrawOriginalWindowsFrame(void (*)());
void CaptureOriginalMapFrame();


#include "rangers_campaign_session.hpp"
#include "rangers_ui_context.hpp"
// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef NDEBUG
#error Global UI evidence requires assertions
#endif
#include "rangers_global_ui_session.hpp"
#include "rangers_script_session.hpp"
#include "rangers_host_session.hpp"
#include "ec_file_adapter.hpp"
#include "runtime_support.hpp"
#include "units/EC_BlockPar.hpp"
#include "units/EC_Expression.hpp"
#include "units/EC_Str.hpp"
#include "units/GR_Main.hpp"
#include "units/GR_GraphBuf.hpp"
#include "units/Globals.hpp"
#include "units/GlobalsV.hpp"
#include "units/aConst.hpp"
#include "units/aPlayer.hpp"
#include "units/aSaveLoad.hpp"
#include "units/WindowsSdk.hpp"
#include "types/GI_MessageLoop.hpp"
#include "types/aEFilm.hpp"
#include "types/fLoad.hpp"
#include "types/aSaveLoad.hpp"
#include "units/fGov.hpp"
#include <cassert>
#include <cstdio>
#include <memory>
#include <stdexcept>
namespace m=srhd_awa::matrixgame;
namespace {
template<class T>struct OriginalDelete{void operator()(T* p)const{pas::free(p);}};
template<class T>using Owner=std::unique_ptr<T,OriginalDelete<T>>;
template<class F>void Reject(F action){bool rejected=false;try{action();}catch(...){rejected=true;}assert(rejected);}
void Empty(){
 assert(!Globals::CacheLoader && !aSaveLoad::SaveWriter && !Globals::SpaceProcess && !Globals::PrimaryFilm && !Globals::SecondaryFilm && !Globals::SpaceObjectUiLoop && !Globals::AchievementsScreen && !Globals::PlanetSpaceTemplates.length());
 GlobalsV::TGameScreenId id{};for(auto range=pas::for_to<GlobalsV::TGameScreenId>(GlobalsV::screenNone,GlobalsV::screenAchievements);range.next(id);)assert(!GlobalsV::RegisteredScreens[id]);
}

}

// Exercises original game orders and turn workers. No location/ship/world
// fields are assigned by this fixture, and no save-file APIs are called.
#include "units/aCalc.hpp"
#include "types/aPlanet.hpp"
#include "types/aShip.hpp"
#include "types/ThreadCalc.hpp"
void ExerciseOriginalLanding(){
 auto* player=aPlayer::GetPlayer();assert(player && player->CurrentStar);
 auto* target=player->HomePlanet;assert(target && target->CurrentStar==player->CurrentStar && target->OwnerId!=aGalaxyStruct::oiUninhabited);
 const auto initial_turn=aGalaxy::Galaxy->CurrentTurn;
 std::printf("NAVIGATION initial_turn=%d planet=%d docked=%d speed=%d target_id=%u\n",initial_turn,player->CurrentPlanet!=nullptr,player->DockedTo!=nullptr,int(player->Speed),unsigned(target->Id));
 auto step=[]{
  aCalc::CalculatePlayerStarTurnAndWait();assert(!GR_Main::ExitScreenLoop && aPlayer::GetPlayer());
  aCalc::CalculateGalaxyTurnAndWait();assert(!GR_Main::ExitScreenLoop && aPlayer::GetPlayer());
 };
 if(player->CurrentPlanet!=target){
  if(player->IsDocked()){
   player->OrderTakeoff();assert(player->Order==aShip::soTakeoff);
   step();assert(player->InNormalSpace());
   std::printf("NAVIGATION original_takeoff=PASS turn=%d\n",aGalaxy::Galaxy->CurrentTurn);
  }
  player->OrderLanding(target,false);assert(player->Order==aShip::soLand && player->OrderTarget==target);
  int turns=0;
  while(player->CurrentPlanet!=target && turns<80){
   step();++turns;assert(player==aPlayer::GetPlayer());
   std::printf("NAVIGATION travel_turn=%d order=%u planet=%d docked=%d\n",aGalaxy::Galaxy->CurrentTurn,unsigned(player->Order),player->CurrentPlanet!=nullptr,player->DockedTo!=nullptr);
  }
 }
 assert(player->CurrentPlanet==target && !player->DockedTo && player->CurrentStar==target->CurrentStar);
 std::printf("NAVIGATION original_landing=PASS elapsed_turns=%d player_location_unmodified=PASS no_save_load=PASS\n",aGalaxy::Galaxy->CurrentTurn-initial_turn);
}

// Genuine Gov OnOpen -> memory snapshot -> Robot::FRun -> MatrixGame ->
// original result processing. The UI StartPlanetBattle* auto-save handler is
// outside this fixture's entry boundary. Transition/map/difficulty are inputs;
// the result, statistics, rewards and history are never supplied by the test.
#include "rangers_legacy_presentation.hpp"
#include "units/aRanger.hpp"
#include "units/GI_MessageLoop.hpp"
#include "units/fGov.hpp"
#include "renderer_platform.hpp"
void QueryCallerDesktop(std::uintptr_t,void*);
void CaptureCallerGammaBeforeBattle();
void VerifyCallerGammaAfterBattle();
std::uint32_t AttachRangersReferenceWindow(void*);
void DetachRangersReferenceWindow();
#ifndef MATRIXGAME_GOV_DIFFICULTY
#define MATRIXGAME_GOV_DIFFICULTY 1
#endif
#ifndef MATRIXGAME_CAMPAIGN_DIFFICULTY
#define MATRIXGAME_CAMPAIGN_DIFFICULTY 2
#endif

int RunOriginalWindowsGame(void* module,void* hwnd,std::uintptr_t api,std::uintptr_t raw,
 platform3g::Window& window,platform3g::Device& device,bool interactive)try{
 HostClean();MatrixClean();Empty();const auto cwd=std::filesystem::current_path();
 diagnostic::Journal journal(std::filesystem::path(output_root)/"journals","E602-Gov-original-FRun",hosted_map_source_sha);diagnostic::Binding journal_binding(journal);
 {
  RangersHostSession host(RangersHostOptions{},RangersDeferredCallbacksTag{});
  output_paths::NativeScope outputs(output_root.c_str());
  GR_Main::MainWindowHandle=AttachRangersReferenceWindow(hwnd);
  struct BorrowedCaller {
   ~BorrowedCaller(){GR_Main::Direct3DDevice=nullptr;GR_Main::Direct3D=nullptr;DetachRangersReferenceWindow();}
  } borrowed;
  RangersLegacyWindowBinding real_window(GR_Main::MainWindowHandle,hwnd);
  GR_Main::Direct3D=pas::ComView<Direct3D9::IDirect3D9_Tag>(reinterpret_cast<void*>(api));
  GR_Main::Direct3DDevice=pas::ComView<Direct3D9::IDirect3DDevice9_Tag>(reinterpret_cast<void*>(raw));
  auto settings=SRobotsSettings::generate_default_settings();settings.FDirect3D=reinterpret_cast<void*>(api);settings.FD3DDevice=reinterpret_cast<void*>(raw);settings.m_ResolutionX=1024;settings.m_ResolutionY=768;
  OriginalGameOptions options;options.module=module;options.window=hwnd;options.seed=37;options.window_provider=&window;options.device_provider=&device;options.resource_root=matrix_root.c_str();options.settings=&settings;
  NativeRangersInterface binding(options,RangersLegacyReferenceTag{});binding.Install(MakeRangersHostCallbacks());
  m::RangersUiContext ui_context;
  m::RangersScriptSession scripts;
  std::puts("GOV_FRUN production_UI_context=ACTIVE original_CFG_TCC_canvas_palette_cursors=PASS");
  GR_Main::PresentationWidth=1024;GR_Main::PresentationHeight=768;GR_Main::WindowedModeRequested=true;GR_Main::DisableTripleBuffer=true;GR_Main::AlternateViewportEnabled=false;
  QueryCallerDesktop(api,&GR_Main::DesktopDisplayMode);GR_Main::Direct3DPresentParameters.Windowed=true;
  const auto old_cursor=GR_Main::CustomCursorEnabled;GR_Main::CustomCursorEnabled=false;
  struct CursorRestore{std::uint8_t value;~CursorRestore(){GR_Main::CustomCursorEnabled=value;}} cursor{old_cursor};
  m::RangersGlobalUiSession ui;
  const auto previous_screen=GlobalsV::CurrentScreenId;GlobalsV::CurrentScreenId=GlobalsV::screenIntroduction;
  {
   m::RangersCampaignOptions campaign_options;campaign_options.difficulty.fill(MATRIXGAME_CAMPAIGN_DIFFICULTY);
   m::RangersCampaignSession campaign(campaign_options);ExerciseOriginalLanding();
   auto* gov=Globals::GovernmentScreen;gov->InitializeLayout();assert(gov->MainPanel->Screen==gov);
   struct GovernmentLoop {
    fGov::TfGov* gov;GlobalsV::TGameScreenId previous;pas::List* previous_stack;
    explicit GovernmentLoop(fGov::TfGov* p):gov(p),previous(GlobalsV::CurrentScreenId),previous_stack(GI_MessageLoop::MessageLoopStack){GlobalsV::CurrentScreenId=GlobalsV::screenGovernment;GI_MessageLoop::PushMessageLoop(gov);}
    ~GovernmentLoop(){GI_MessageLoop::PopMessageLoop(gov);if(!previous_stack){assert(pas::list_count(GI_MessageLoop::MessageLoopStack)==0);pas::free(GI_MessageLoop::MessageLoopStack);GI_MessageLoop::MessageLoopStack=nullptr;}GlobalsV::CurrentScreenId=previous;}
   } active(gov);
   gov->OnOpen();gov->OnClose();
   std::u16string selected_map=u"winter1_1e.cmap";
   if(interactive)if(const auto* chosen=std::getenv("SRHD_HOSTVIEW_BATTLE_MAP")){
    selected_map.clear();for(const unsigned char ch:std::string_view(chosen)){
     selected_map+=ch>='A' && ch<='Z'?char16_t(ch+'a'-'A'):char16_t(ch);
    }
    selected_map+=u".cmap";
   }
   int index=-1;
   for(int i=0;i<Globals::RobotMapDefinitions.length();++i){
    std::u16string normalized(pas::view(Globals::RobotMapDefinitions[i].Map));for(auto& ch:normalized)if(ch>=u'A' && ch<=u'Z')ch+=u'a'-u'A';
    std::u16string_view name(normalized);const auto slash=name.find_last_of(u"/\\");if(slash!=name.npos)name.remove_prefix(slash+1);
    if(name==selected_map){assert(index<0);index=i;}
   }
   if(index<0){
    for(int i=0;i<Globals::RobotMapDefinitions.length();++i){const auto value=static_cast<pas::AnsiString>(Globals::RobotMapDefinitions[i].Map);std::printf("GOV_MAP id=%d path=%.*s\n",Globals::RobotMapDefinitions[i].Id,int(value.length()),reinterpret_cast<const char*>(value.data()));}
    throw std::runtime_error("selected map is absent from the original Gov definitions");
   }
   RangersCallerPresentation caller_presentation(window,device,[&]{return window.Attach(&platform3g::WindowProcedure);});
   const int battle_count=interactive?1:BattleRunCount();
   for(int battle_index=0;battle_index<battle_count;++battle_index){
    campaign_build_commands=0;campaign_order_polls=0;campaign_design_selected=false;campaign_last_squad_time=-30000;
    std::printf("GOV_FRUN battle_index=%d begin\n",battle_index+1);
#ifdef _WIN32
   RecordBattleResources("campaign_before",battle_index+1,device);
#endif
   auto* player=aPlayer::GetPlayer();const auto player_id=player->Id;const auto planet_id=player->CurrentPlanet->Id;
   const auto turn=campaign.Galaxy().CurrentTurn,money=player->Money,battles=player->PlanetBattles,history=player->PlanetBattleHistory.length();
   const auto map_id=Globals::RobotMapDefinitions[index].Id;
   constexpr int difficulty=MATRIXGAME_GOV_DIFFICULTY;static_assert(difficulty>=1 && difficulty<=3);
   gov->PlanetBattleMapId=map_id;fGov::GovernmentBattleDifficulty=difficulty;gov->PendingTransition=1;
   GR_Main::ApplyGammaRamp(GR_Main::DisplayBrightness,GR_Main::DisplayContrast);CaptureCallerGammaBeforeBattle();
   std::printf("GOV_FRUN entry_boundary=OnOpen map_id=%d difficulty=%d real_campaign_planet=PASS ui_autosave_handler=NOT_RUN\n",map_id,difficulty);
   if(interactive){
#ifdef _WIN32
    srhd_awa::hostview::play_battle(hwnd, [](void* screen){static_cast<fGov::TfGov*>(screen)->OnOpen();}, gov);
    if(!caller_presentation.WindowOwned() || caller_presentation.BattleActive())
     throw std::runtime_error("interactive battle did not release its caller lease");
    VerifyCallerGammaAfterBattle();
    MatrixClean();
    gov->OnClose();
    break;
#else
    throw std::runtime_error("interactive MatrixGame needs Windows D3D9");
#endif
   }
   Driver backend;
#ifdef _WIN32
   backend.measured_device=&device;backend.measured_battle=battle_index+1;
#endif
   {native_loop::Scope loop(backend);gov->OnOpen();}
   assert(caller_presentation.WindowOwned() && !caller_presentation.BattleActive());std::puts("CALLER_LEASE natural_return_window_owned=PASS battle_lease_released=PASS");
   VerifyCallerGammaAfterBattle();MatrixClean();assert(!GR_Main::RobotBattleActive && !GlobalsV::MemorySnapshotActive && !aSaveLoad::MemorySnapshotBuffer);
   assert(srhd_awa::platform::renderer_platform::PresentationCount()>0 && srhd_awa::platform::renderer_platform::LastPresentationHash()!=0);
   assert(backend.natural_outcome==2 || backend.natural_outcome==3);assert(gov->PendingTransition==backend.natural_outcome && GlobalsV::RequestedScreenId==GlobalsV::screenGovernment);
   player=aPlayer::GetPlayer();assert(player && player->Id==player_id && player->CurrentPlanet && player->CurrentPlanet->Id==planet_id && campaign.Galaxy().CurrentTurn==turn);
   const auto& actual=Robot::RobotBattleStatistics;const auto& expected=backend.expected;
   assert(actual.SignedTimeMs==expected.m_Time && actual.RobotsBuilt==expected.m_BuildRobot && actual.RobotsDestroyed==expected.m_KillRobot && actual.TurretsBuilt==expected.m_BuildTurret && actual.TurretsDestroyed==expected.m_KillTurret && actual.BuildingsDestroyed==expected.m_KillBuilding);
   gov->OnClose();gov->OnOpen();assert(gov->PendingTransition==0 && !GR_Main::ExitScreenLoop);
   assert(player==aPlayer::GetPlayer() && player->PlanetBattleHistory.length()==history+1 && player->LastPlanetBattleTurn==turn && player->Money>=money);
   const auto& record=player->PlanetBattleHistory[history];assert(record.MapId==map_id && record.CompletionMode==backend.natural_outcome && record.ResultCode==difficulty && record.DateTurn==turn);
   assert(record.Statistics.SignedTimeMs==actual.SignedTimeMs && record.Statistics.RobotsBuilt==actual.RobotsBuilt && record.Statistics.RobotsDestroyed==actual.RobotsDestroyed && record.Statistics.TurretsBuilt==actual.TurretsBuilt && record.Statistics.TurretsDestroyed==actual.TurretsDestroyed && record.Statistics.BuildingsDestroyed==actual.BuildingsDestroyed);
   assert(player->PlanetBattles==battles+(backend.natural_outcome==3?1:0) && gov->DialogText.length()>0);
   std::printf("GOV_FRUN actual_outcome=%d original_Gov_history=PASS actual_statistics=PASS reward_delta=%d restored_player_planet=PASS result_dialog_units=%zu requested_Gov_return=PASS no_save_file_API=PASS\n",backend.natural_outcome,player->Money-money,std::size_t(gov->DialogText.length()));
   gov->OnClose();
#ifdef _WIN32
   RecordBattleResources("campaign_after",battle_index+1,device);
#endif
   std::printf("GOV_FRUN battle_index=%d completed\n",battle_index+1);
   }
  }
  GlobalsV::CurrentScreenId=previous_screen;
  Robot::FinalizeRobotRuntime();assert(!Robot::RobotInterface && !g_RangersInterface && !EngineCallbacks::Bound());
  assert(std::filesystem::current_path()==cwd && EC_HsFile::LooseFileRoot==pas::AnsiString());
 }
 HostClean();MatrixClean();Empty();journal.RequireHealthy();
#ifdef _WIN32
 RecordBattleResources("shutdown",0,device);
#endif
 std::puts("GOV_FRUN original_campaign_UI_script_host_cleanup=PASS");return 0;
}catch(const pas::Raised& e){const auto* error=pas::class_cast_if<pas::Exception*>(e.object.get());if(error)std::printf("GOV_FRUN_FAILURE Pascal=%.*s\n",int(error->message.length()),reinterpret_cast<const char*>(error->message.data()));return 91;}
catch(const std::exception& e){std::printf("GOV_FRUN_FAILURE CXX=%s\n",e.what());return 92;}
