// SPDX-License-Identifier: GPL-2.0-or-later
#include "native_rangers_canvas.hpp"
#include "frame_intervals.hpp"
#include "rangers_canvas_pixels.hpp"
#include "rangers_canvas_state.hpp"
#include "platform_switch.hpp"
#include "native_texture.hpp"
#include "native_surfaces.hpp"
#include "campaign_planet_packet.hpp"
#include "campaign_alpha_packet.hpp"
#include "native_profile_clock.hpp"
#include "native_diagnostic_journal.hpp"
#include "transition_backend.hpp"
#include "../../switch/platform/arcade_polygon_batch.hpp"
#include "../../switch/platform/rangers_frame_work.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>
namespace srhd_awa::matrixgame {
namespace p=platform3g;
namespace renderer=srhd_awa::platform::renderer_platform;
namespace frame_work=srhd_awa::platform::rangers_frame_work;
struct NativeRangersCanvas::Impl final:renderer::Rgb565Presenter {
 p::DekoDevice& device;
 bool arcade_gpu_polygons;
 bool campaign_gpu_planets;
 campaign_planet::Packet planet_packet;
 bool campaign_gpu_alpha;
 campaign_alpha::Packet alpha_packet;
 std::array<unsigned,3> alpha_validation_remaining{3,3,3};
 std::array<bool,3> alpha_failed{};
 unsigned planet_validation_remaining=3;
 profile_clock::Timestamp perf_start{},perf_previous_frame{};
 std::uint64_t perf_frames{},perf_copy_us{},perf_present_us{},perf_total_us{};
 FrameIntervals perf_intervals;
 struct PointerWork {std::uint64_t calls{},sum{},maximum{};};
 std::array<PointerWork,2> pointer_work{};
 bool perf_has_previous_frame{};
 int perf_screen{};
 struct Texture {
  IDirect3DTexture9* value{};
  int width{},height{};
  ~Texture(){if(value)native_texture::Release(value);}
  void Swap(Texture& other) noexcept {
   std::swap(value,other.value);
   std::swap(width,other.width);
   std::swap(height,other.height);
  }
 } texture;
 renderer::Rgb565PresentationScope registration;
 explicit Impl(p::DekoDevice& d, bool arcade_gpu, bool campaign_gpu, bool alpha_gpu):device(d),arcade_gpu_polygons(arcade_gpu),campaign_gpu_planets(campaign_gpu),campaign_gpu_alpha(alpha_gpu),registration(*this){}
 bool ArcadePolygonsEnabled() const noexcept override {return arcade_gpu_polygons;}
 bool CampaignPlanetsEnabled() const noexcept override {return campaign_gpu_planets;}
 bool CampaignAlphaEnabled() const noexcept override {return campaign_gpu_alpha;}
 bool DrawCampaignAlpha(const renderer::CampaignAlphaRequest& request) override {
  const auto mode=unsigned(request.mode);
  if(!campaign_gpu_alpha || mode>=alpha_failed.size() || alpha_failed[mode] || device.HasNativeFrame() || !renderer::LargeCampaignAlpha(request))return false;
  try {
   const auto start=profile_clock::Now();
   if(!alpha_packet.Build(request))return false;
   const bool verify=alpha_validation_remaining[mode]!=0 && request.reference_draw;
   auto reference=verify?alpha_packet.output:std::vector<std::uint32_t>{};
   const auto packed=profile_clock::Now();
   device.DispatchCampaignAlpha(alpha_packet.input,alpha_packet.output,alpha_packet.pairs,alpha_packet.height);
   const auto dispatched=profile_clock::Now();
   if(verify){
    request.reference_draw(request,reference.data(),alpha_packet.pairs*4);
    if(reference!=alpha_packet.output)throw std::runtime_error("alpha compute RGB565 reference mismatch");
    --alpha_validation_remaining[mode];
    std::fprintf(stderr,"[CAMPAIGN_ALPHA_GPU] mode=%u reference_match remaining=%u\n",mode,alpha_validation_remaining[mode]);
   }
   const auto before_publish=profile_clock::Now();
   alpha_packet.Publish(request);
   const auto end=profile_clock::Now();
   struct Totals {std::uint64_t calls{},pack_us{},dispatch_us{},publish_us{},input_bytes{},output_bytes{},pixels{};};
   static std::array<Totals,3> totals{};
   static auto window=start;
   auto& t=totals[mode];++t.calls;
   t.pack_us+=profile_clock::ElapsedMicroseconds(start,packed);t.dispatch_us+=profile_clock::ElapsedMicroseconds(packed,dispatched);
   t.publish_us+=profile_clock::ElapsedMicroseconds(before_publish,end);t.input_bytes+=alpha_packet.input.size()*4ull;
   t.output_bytes+=alpha_packet.output.size()*4ull;t.pixels+=std::uint64_t(request.width)*request.height;
   if(profile_clock::HasElapsedMilliseconds(window,end,5000)){
    for(unsigned i=0;i<totals.size();++i){const auto& m=totals[i];if(!m.calls)continue;
     std::fprintf(stderr,"[CAMPAIGN_ALPHA_GPU] mode=%u calls=%llu pack_us=%llu dispatch_us=%llu publish_us=%llu input_bytes=%llu output_bytes=%llu pixels=%llu\n",
        i,(unsigned long long)m.calls,(unsigned long long)m.pack_us,(unsigned long long)m.dispatch_us,(unsigned long long)m.publish_us,
        (unsigned long long)m.input_bytes,(unsigned long long)m.output_bytes,(unsigned long long)m.pixels);
    }
    window=end;totals={};
   }
   return true;
  }catch(const std::exception& error){
   alpha_failed[mode]=true;
   std::fprintf(stderr,"[CAMPAIGN_RENDERER] GPU alpha mode=%u disabled: %s\n",mode,error.what());
   return false;
  }
 }
 bool DrawCampaignPlanet(const renderer::CampaignPlanetRequest& request) override {
  if(!campaign_gpu_planets || device.HasNativeFrame())return false;
  try {
   const auto start=profile_clock::Now();
   if(!planet_packet.Build(request))return false;
   if(planet_packet.output.empty())return true;
   const bool verify=planet_validation_remaining!=0 && request.reference_draw;
   auto reference=verify?planet_packet.output:std::vector<std::uint32_t>{};
   const auto packed=profile_clock::Now();
   device.DispatchCampaignPlanet(planet_packet.input,planet_packet.output,planet_packet.pairs,planet_packet.height);
   const auto dispatched=profile_clock::Now();
   if(verify){
    request.reference_draw(request,reference.data(),planet_packet.pairs*4,planet_packet.width,planet_packet.height,
        planet_packet.left,planet_packet.top);
    if(reference!=planet_packet.output)throw std::runtime_error("planet compute RGB565 reference mismatch");
    --planet_validation_remaining;
    std::fprintf(stderr,"[CAMPAIGN_PLANET_GPU] reference_match remaining=%u verification_us=%llu\n",planet_validation_remaining,
        (unsigned long long)profile_clock::ElapsedMicroseconds(dispatched,profile_clock::Now()));
   }
   const auto before_publish=profile_clock::Now();
   planet_packet.Publish(request);
   const auto end=profile_clock::Now();
   static std::uint64_t calls{},pack_us{},dispatch_us{},publish_us{},input_bytes{},output_bytes{},pixels{};
   static auto window=start;
   ++calls;pack_us+=profile_clock::ElapsedMicroseconds(start,packed);dispatch_us+=profile_clock::ElapsedMicroseconds(packed,dispatched);
   publish_us+=profile_clock::ElapsedMicroseconds(before_publish,end);input_bytes+=planet_packet.input.size()*4ull;
   output_bytes+=planet_packet.output.size()*4ull;pixels+=std::uint64_t(planet_packet.width)*planet_packet.height;
   if(profile_clock::HasElapsedMilliseconds(window,end,5000)){
    std::fprintf(stderr,"[CAMPAIGN_PLANET_GPU] calls=%llu pack_us=%llu dispatch_us=%llu publish_us=%llu input_bytes=%llu output_bytes=%llu pixels=%llu\n",
        (unsigned long long)calls,(unsigned long long)pack_us,(unsigned long long)dispatch_us,(unsigned long long)publish_us,
        (unsigned long long)input_bytes,(unsigned long long)output_bytes,(unsigned long long)pixels);
    window=end;calls=pack_us=dispatch_us=publish_us=input_bytes=output_bytes=pixels=0;
   }
   return true;
  }catch(const std::exception& error){
   campaign_gpu_planets=false;
   std::fprintf(stderr,"[CAMPAIGN_RENDERER] GPU planet path disabled: %s\n",error.what());
   return false;
  }
 }
 bool DrawArcadePolygons(void* pixels,int pitch,int width,int height,renderer::ArcadePolygonClip clip,
                         std::span<const renderer::ArcadePolygonVertex> triangles) override {
  if(!arcade_gpu_polygons || !pixels || device.HasNativeFrame() || triangles.size()%3 ||
     !renderer::ValidArcadeClip(clip,width,height,pitch))return false;
  const auto bounds=renderer::ArcadePolygonBounds(triangles,clip);
  if(!bounds)return true;
  clip=*bounds;
  const unsigned w=unsigned(clip.right-clip.left),h=unsigned(clip.bottom-clip.top);
  const std::size_t row_bytes=std::size_t(w)*2;
  auto* base=static_cast<std::byte*>(pixels)+std::size_t(clip.top)*pitch+std::size_t(clip.left)*2;
  std::unique_ptr<p::DeviceStateLease> state;
  try {
   state=device.CaptureState();
   if(!state)return false;
   std::vector<std::byte> background(row_bytes*h);
   for(unsigned y=0;y<h;++y)std::memcpy(background.data()+y*row_bytes,base+std::size_t(y)*pitch,row_bytes);
   auto session=device.SurfaceSession();
   auto target=session->Create({23,0,0,w,h},false,false);
   session->write(target,background);
   session->Color(target);session->Depth(nullptr);
   for(const auto& word:rangers_canvas::CanvasRaster)
    p::CheckDeviceResult(device.SetRenderState(static_cast<RasterRegister>(word.id),word.id==27?1:word.value),"arcade polygon raster state");
   for(const auto& word:rangers_canvas::CanvasSampler)
    p::CheckDeviceResult(device.SetSamplerState(0,static_cast<SamplerRegister>(word.id),word.value),"arcade polygon sampler state");
   p::CheckDeviceResult(device.ClearTexture(0),"arcade polygon texture detach");
   p::CheckDeviceResult(device.SetFixedVertexLayout(0x44),"arcade polygon XYZRHW diffuse");
   for(const auto [reg,value]:std::array<std::pair<unsigned,unsigned>,7>{{{1,2},{2,0},{4,2},{5,0},{11,0},{24,0},{28,1}}})
    p::CheckDeviceResult(device.SetTextureStageState(0,static_cast<p::TextureStageRegister>(reg),value),"arcade polygon diffuse stage");
   p::CheckDeviceResult(device.SetTextureStageState(1,static_cast<p::TextureStageRegister>(1),1),"arcade polygon disable stage1");
   p::CheckDeviceResult(device.NativeBeginScene(),"arcade polygon BeginScene");
   struct Vertex {float x,y,z,rhw;std::uint32_t color;};
   constexpr std::size_t batch_vertices=3072;
   std::vector<Vertex> vertices;vertices.reserve(batch_vertices);
   for(std::size_t offset=0;offset<triangles.size();offset+=batch_vertices){
    const auto count=std::min(batch_vertices,triangles.size()-offset);vertices.clear();
    for(const auto& point:triangles.subspan(offset,count))
     vertices.push_back({float(point.x)-float(clip.left),float(point.y)-float(clip.top),0,1,point.argb});
    p::CheckDeviceResult(device.NativeDrawUP(4,unsigned(count/3),std::as_bytes(std::span(vertices)),sizeof(Vertex)),"arcade polygon draw");
   }
   p::CheckDeviceResult(device.NativeEndScene(),"arcade polygon EndScene");
   const auto result=native_surfaces::ReadFor(session,target);
   p::CheckDeviceResult(state->Restore(),"arcade polygon restore");state.reset();
   // Publish a complete result only after the GPU and caller-state restoration succeeded.
   for(unsigned y=0;y<h;++y)std::memcpy(base+std::size_t(y)*pitch,result.data()+y*row_bytes,row_bytes);
   return true;
  }catch(const std::exception& error){
   arcade_gpu_polygons=false;
   const auto aborted=state?device.AbortNativeFrame():p::DeviceSuccess;
   const auto restored=state?state->Restore():p::DeviceSuccess;
   std::fprintf(stderr,"[ARCADE_RENDERER] GPU polygon path disabled: %s abort=%08x restore=%08x\n",error.what(),unsigned(aborted),unsigned(restored));
   p::CheckDeviceResult(aborted,"arcade polygon abort");p::CheckDeviceResult(restored,"arcade polygon fallback restore");
   return false;
  }
 }
 bool PrepareLoadingProgress()override{return device.PrepareLoadingProgress();}
 void CompleteLoadingProgress()override{transition::RefreshLoadingCapture(device);}
 renderer::PresentationDiagnostics Present(const void* pixels,int pitch,int width,int height)override{
  const auto frame_start=profile_clock::Now();
  const auto screen=renderer::CurrentRgb565Screen();
  const auto pointer_dispatches=frame_work::TakePointerDispatches(screen);
  if(screen!=perf_screen){
   perf_screen=screen;
   perf_frames=perf_copy_us=perf_present_us=perf_total_us=0;
   perf_intervals.Reset();
   pointer_work={};
   perf_has_previous_frame=false;
  }
  if(!perf_frames)perf_start=frame_start;
  if(perf_has_previous_frame)
   perf_intervals.Add(profile_clock::ElapsedMicroseconds(perf_previous_frame,frame_start));
  perf_previous_frame=frame_start;
  perf_has_previous_frame=true;
  if(!pixels)throw std::invalid_argument("native Rangers canvas pixels missing");
  // Never let this presenter's rollback cancel a frame owned by MatrixGame.
  if(device.HasNativeFrame())throw std::logic_error("native frame already acquired");
  const auto extent=device.DrawableExtent();const auto ow=extent.right-extent.left,oh=extent.bottom-extent.top;
  const auto plan=rangers_canvas::Layout(pitch,width,height,ow,oh);
  auto state=device.CaptureState();if(!state)throw std::runtime_error("native Rangers canvas state capture returned no owner");
  struct Restore {
   p::DekoDevice& device;std::unique_ptr<p::DeviceStateLease>& state;bool done{};
   ~Restore(){if(!done){
    const auto aborted=device.AbortNativeFrame();if(aborted)diagnostic::Record("failed","Rangers.canvas.abort",{},aborted);
    if(state){const auto restored=state->Restore();if(restored)diagnostic::Record("failed","Rangers.canvas.restore",{},restored);}
   }}
  } restore{device,state};
  Texture pending;
  auto* frame_texture=texture.value;
  if(!frame_texture || texture.width!=width || texture.height!=height){
   p::CheckDeviceResult(native_texture::CreateStreamedCanvas(device.TextureSession(),width,height,&pending.value),"Rangers RGB565 streamed texture Create");
   pending.width=width;pending.height=height;
   frame_texture=pending.value;
  }
  device.BeginNativeCanvasFrame(frame_texture,{static_cast<const std::byte*>(pixels),plan.source_bytes},pitch,0xff000000);
  const auto copy_end=profile_clock::Now();
  for(const auto& word:rangers_canvas::CanvasRaster)
   p::CheckDeviceResult(device.SetRenderState(static_cast<RasterRegister>(word.id),word.value),"Rangers canvas raster state");
  for(const auto& word:rangers_canvas::CanvasSampler)
   p::CheckDeviceResult(device.SetSamplerState(0,static_cast<SamplerRegister>(word.id),word.value),"Rangers canvas sampler state");
  p::CheckDeviceResult(device.SetFixedVertexLayout(0x144),"Rangers canvas XYZRHW diffuse tex1");
  for(const auto [reg,value]:std::array<std::pair<unsigned,unsigned>,7>{{{1,2},{2,2},{4,2},{5,2},{11,0},{24,0},{28,1}}})
   p::CheckDeviceResult(device.SetTextureStageState(0,static_cast<p::TextureStageRegister>(reg),value),"Rangers canvas texture select");
  p::CheckDeviceResult(device.SetTextureStageState(1,static_cast<p::TextureStageRegister>(1),1),"Rangers canvas disable stage1");
  p::CheckDeviceResult(device.NativeBeginScene(),"Rangers canvas BeginScene");
  p::CheckDeviceResult(device.SetVideoViewport({0,0,std::uint32_t(ow),std::uint32_t(oh),0,1}),"Rangers canvas full viewport");
  const float left=float(plan.x)-.5f,top=float(plan.y)-.5f,right=float(plan.x+plan.draw_width)-.5f,bottom=float(plan.y+plan.draw_height)-.5f;
  const std::array<rangers_canvas::Vertex,4> vertices{{{left,top,0,1,0xffffffff,0,0},{left,bottom,0,1,0xffffffff,0,1},{right,top,0,1,0xffffffff,1,0},{right,bottom,0,1,0xffffffff,1,1}}};
  p::CheckDeviceResult(device.NativeDrawUP(5,2,std::as_bytes(std::span{vertices}),sizeof(rangers_canvas::Vertex)),"Rangers canvas draw");
  p::CheckDeviceResult(device.NativeEndScene(),"Rangers canvas EndScene");
  const auto present_start=profile_clock::Now();
  device.PresentNativeFrame();
  const auto present_end=profile_clock::Now();
  if(pointer_dispatches[0] || pointer_dispatches[1]){
   const auto now=platform::clock::Microseconds();
   for(unsigned source=0;source<pointer_dispatches.size();++source){
    if(!pointer_dispatches[source])continue;
    auto& work=pointer_work[source];
    const auto elapsed=now-pointer_dispatches[source];
    ++work.calls;work.sum+=elapsed;work.maximum=std::max(work.maximum,elapsed);
   }
  }
  p::CheckDeviceResult(state->Restore(),"Rangers canvas restore caller state");state.reset();restore.done=true;
  if(pending.value)texture.Swap(pending);
  const auto end=profile_clock::Now();
  ++perf_frames;
  perf_copy_us+=profile_clock::ElapsedMicroseconds(frame_start,copy_end);
  perf_present_us+=profile_clock::ElapsedMicroseconds(present_start,present_end);
  perf_total_us+=profile_clock::ElapsedMicroseconds(frame_start,end);
  if(profile_clock::HasElapsedMilliseconds(perf_start,end,5000)){
   const auto elapsed=profile_clock::ElapsedMicroseconds(perf_start,end);
   const auto gaps=perf_intervals.Read();
   std::printf("[UI_PERF] screen=%d frames=%llu elapsed_us=%llu fps=%.2f avg_prepare_us=%llu avg_present_us=%llu avg_canvas_us=%llu max_frame_gap_us=%llu gap_samples=%llu gap_percentiles_valid=%u p50_gap_us=%llu p95_gap_us=%llu p99_gap_us=%llu over_33ms=%llu over_50ms=%llu over_100ms=%llu\n",
    perf_screen,(unsigned long long)perf_frames,(unsigned long long)elapsed,double(perf_frames)*1'000'000.0/double(elapsed),
    (unsigned long long)(perf_copy_us/perf_frames),(unsigned long long)(perf_present_us/perf_frames),(unsigned long long)(perf_total_us/perf_frames),
    (unsigned long long)gaps.maximum_us,(unsigned long long)gaps.count,unsigned(gaps.percentiles_valid),
    (unsigned long long)gaps.p50_us,(unsigned long long)gaps.p95_us,(unsigned long long)gaps.p99_us,
    (unsigned long long)gaps.over_33ms,(unsigned long long)gaps.over_50ms,(unsigned long long)gaps.over_100ms);
   for(unsigned source=0;source<pointer_work.size();++source){
    const auto& work=pointer_work[source];
    if(work.calls)std::printf("[UI_INPUT] screen=%d source=%s samples=%llu avg_dispatch_to_present_us=%llu max_dispatch_to_present_us=%llu\n",
     perf_screen,source?"touch":"pointer",(unsigned long long)work.calls,
     (unsigned long long)(work.sum/work.calls),(unsigned long long)work.maximum);
   }
   pointer_work={};
   perf_frames=perf_copy_us=perf_present_us=perf_total_us=0;
   perf_intervals.Reset();
  }
  return {true,true,true,ow,oh,plan.x,plan.y,plan.draw_width,plan.draw_height};
 }
};
NativeRangersCanvas::NativeRangersCanvas(p::DekoDevice& device,bool arcade_gpu,bool campaign_gpu,bool alpha_gpu):impl_(std::make_unique<Impl>(device,arcade_gpu,campaign_gpu,alpha_gpu)){}
NativeRangersCanvas::~NativeRangersCanvas()=default;
}
