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
#include "campaign_sprite_packet.hpp"
#include "campaign_destination.hpp"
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
 campaign_sprite::Packet sprite_packet;
 bool campaign_gpu_sprites;
 bool campaign_gpu_frame;
 bool campaign_gpu_ui;
 std::vector<std::uint32_t> frame_rollback,frame_reference,frame_expected;
 std::uint64_t frame_direct_uploads{},frame_direct_upload_bytes{};
 bool sprite_failed{};
 std::array<unsigned,unsigned(renderer::CampaignSpriteMode::ShadowPixel)+1> sprite_validation_remaining{};
 std::array<unsigned,3> alpha_validation_remaining{3,3,3};
 std::array<bool,3> alpha_failed{};
 struct AlphaTiming {std::uint64_t cpu_us{},gpu_us{};unsigned samples{};};
 AlphaTiming bgra_timing;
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
 explicit Impl(p::DekoDevice& d, bool arcade_gpu, bool campaign_gpu, bool alpha_gpu,bool sprites_gpu,bool frame_gpu,bool ui_gpu):device(d),arcade_gpu_polygons(arcade_gpu),campaign_gpu_planets(campaign_gpu),campaign_gpu_alpha(alpha_gpu),campaign_gpu_sprites(sprites_gpu),campaign_gpu_frame(frame_gpu),campaign_gpu_ui(ui_gpu),registration(*this){sprite_validation_remaining.fill(3);}
 bool ArcadePolygonsEnabled() const noexcept override {return arcade_gpu_polygons;}
 bool CampaignPlanetsEnabled() const noexcept override {return campaign_gpu_planets;}
 bool CampaignAlphaEnabled() const noexcept override {return campaign_gpu_alpha;}
 bool CampaignSpritesEnabled() const noexcept override {return campaign_gpu_sprites && !sprite_failed;}
 bool CampaignUiEnabled() const noexcept override {return campaign_gpu_ui && !sprite_failed;}
 void* AllocateCampaignFrame(const void* owner,int width,int height,int pitch)override{
  if(!campaign_gpu_frame)return nullptr;
  try{
   auto* pixels=device.AllocateCampaignFrame(owner,width,height,pitch);
   std::fprintf(stderr,"[CAMPAIGN_FRAME_GPU] allocation=%s width=%d height=%d pitch=%d\n",pixels?"shared":"cpu",width,height,pitch);
   return pixels;
  }catch(const std::exception& error){
   campaign_gpu_frame=false;std::fprintf(stderr,"[CAMPAIGN_FRAME_GPU] allocation fallback: %s\n",error.what());return nullptr;
  }
 }
 bool ReleaseCampaignFrame(const void* owner,const void* pixels)noexcept override{return device.ReleaseCampaignFrame(owner,pixels);}
 template<class Packet,class Request,class Reference>
 bool ComposeSharedFrame(const Packet& packet,const Request& request,std::span<std::uint32_t> input,
                         CampaignComputeProgram program,void* pixels,int width,int height,const CampaignFrameLayout& layout,
                         bool verify,Reference draw_reference,AlphaTiming* timing=nullptr){
  if(!campaign_gpu_frame || !device.MatchesCampaignFrame(pixels,width,height,layout.pitch))return false;
  const auto start=profile_clock::Now();
  const int aligned_left=layout.left&~1,aligned_width=int(layout.Pairs())*2;
  const auto words=std::size_t(layout.Pairs())*layout.height;
  frame_rollback.resize(words);
  campaign_destination::Read(frame_rollback,pixels,layout.pitch,aligned_left,layout.top,aligned_width,layout.height);
  std::uint64_t reference_us=0,verification_us=0;
  if(verify){
   const auto verification_start=profile_clock::Now();
   frame_reference.resize(packet.OutputWords());packet.ReadDestination(request,frame_reference);
   const auto reference_start=profile_clock::Now();
   draw_reference(frame_reference.data());
   reference_us=profile_clock::ElapsedMicroseconds(reference_start,profile_clock::Now());
   frame_expected=frame_rollback;
   campaign_destination::Publish(frame_reference,frame_expected.data(),aligned_width*2,layout.left&1,0,layout.width,layout.height);
   verification_us=profile_clock::ElapsedMicroseconds(verification_start,profile_clock::Now());
  }
  Packet::FrameOutput(input,layout);
  const auto packed=profile_clock::Now();
  try{
   device.DispatchCampaignFrame(program,input,pixels,width,height,layout);
   if(verify){
    const auto verification_start=profile_clock::Now();
    const auto* base=static_cast<const std::byte*>(pixels)+layout.FirstByte();
    for(int y=0;y<layout.height;++y)
     if(std::memcmp(base+std::size_t(y)*layout.pitch,frame_expected.data()+std::size_t(y)*layout.Pairs(),std::size_t(aligned_width)*2))
      throw std::runtime_error("shared RGB565 frame reference mismatch");
    verification_us+=profile_clock::ElapsedMicroseconds(verification_start,profile_clock::Now());
   }
  }catch(...){
   campaign_destination::Publish(frame_rollback,pixels,layout.pitch,aligned_left,layout.top,aligned_width,layout.height);
   throw;
  }
  const auto end=profile_clock::Now();
  struct Totals {std::uint64_t passes{},rollback_bytes{},prepare_us{},dispatch_us{};};
  static std::array<Totals,3> totals{};static auto window=start;
  auto& total=totals[unsigned(program)];++total.passes;total.rollback_bytes+=words*4;
  total.prepare_us+=profile_clock::ElapsedMicroseconds(start,packed);total.dispatch_us+=profile_clock::ElapsedMicroseconds(packed,end);
  if(profile_clock::HasElapsedMilliseconds(window,end,5000)){
   for(unsigned i=0;i<totals.size();++i){const auto& t=totals[i];if(!t.passes)continue;
    std::fprintf(stderr,"[CAMPAIGN_FRAME_GPU] program=%u passes=%llu rollback_bytes=%llu prepare_us=%llu dispatch_us=%llu\n",
       i,(unsigned long long)t.passes,(unsigned long long)t.rollback_bytes,(unsigned long long)t.prepare_us,(unsigned long long)t.dispatch_us);
   }
   totals={};window=end;
  }
  if(timing && verify){
   ++timing->samples;timing->cpu_us+=reference_us;
   const auto elapsed=profile_clock::ElapsedMicroseconds(start,end);
   timing->gpu_us+=elapsed>verification_us?elapsed-verification_us:0;
  }
  return true;
 }
 bool DrawCampaignSprites(const renderer::CampaignSpriteBatchRequest& request) override {
  if(!(request.ui?CampaignUiEnabled():CampaignSpritesEnabled()) || device.HasNativeFrame() || !request.reference_draw)return false;
  // Synchronous dispatch and cache maintenance cost more than small CPU blits.
  // Count actual plane extents instead of the full bounding rectangle of text/lines.
  if(request.ui){
   using Mode=renderer::CampaignSpriteMode;
   if(std::all_of(request.planes.begin(),request.planes.end(),[](const auto& plane){
      return plane.mode==Mode::MaskWord || plane.mode==Mode::MaskAlpha || plane.mode==Mode::ShadowPixel ||
             (plane.source_width==1 && plane.source_height==1);}))return false;
  }
  try {
   const auto start=profile_clock::Now();
   if(!sprite_packet.Plan(request))return false;
   if(sprite_packet.covered_pixels<32768 || std::uint64_t(sprite_packet.width)*sprite_packet.height>sprite_packet.covered_pixels*3)return false;
   std::array<bool,unsigned(renderer::CampaignSpriteMode::ShadowPixel)+1> modes{};
   for(const auto& plane:request.planes)modes[unsigned(plane.mode)]=true;
   bool verify=false;
   for(unsigned i=0;i<modes.size();++i)verify|=modes[i] && sprite_validation_remaining[i]!=0;
   const auto verified=[&]{
    for(unsigned i=0;i<modes.size();++i)if(modes[i] && sprite_validation_remaining[i]){
     --sprite_validation_remaining[i];
     std::fprintf(stderr,"[CAMPAIGN_SPRITE_GPU] mode=%u reference_match remaining=%u\n",i,sprite_validation_remaining[i]);
    }
   };
   auto input=device.PrepareCampaignInput(sprite_packet.input_words);
   if(!sprite_packet.Pack(request,input))return false;
   // Paired additive RLE uses a row-serial shader; hardware traces showed a large regression.
   if(input[9]&0x80000000u)return false;
   if(ComposeSharedFrame(sprite_packet,request,input,CampaignComputeProgram::Sprite,request.pixels,request.width,request.height,
       {request.pitch,sprite_packet.left,sprite_packet.top,sprite_packet.width,sprite_packet.height},verify,
       [&](void* reference){for(const auto& plane:request.planes)request.reference_draw(plane,reference,sprite_packet.pairs*4,sprite_packet.left,sprite_packet.top);})){
    if(verify)verified();
    return true;
   }
   auto output=device.PrepareCampaignOutput(sprite_packet.OutputWords());
   sprite_packet.ReadDestination(request,output);
   std::vector<std::uint32_t> reference;
   if(verify){reference.resize(output.size());sprite_packet.ReadDestination(request,reference);}
   const auto packed=profile_clock::Now();
   device.DispatchCampaignSprites(input,sprite_packet.pairs,sprite_packet.height);
   const auto dispatched=profile_clock::Now();
   if(verify){
    for(const auto& plane:request.planes)request.reference_draw(plane,reference.data(),sprite_packet.pairs*4,sprite_packet.left,sprite_packet.top);
    if(!std::equal(reference.begin(),reference.end(),output.begin()))throw std::runtime_error("sprite batch RGB565 reference mismatch");
    verified();
   }
   const auto before_publish=profile_clock::Now();sprite_packet.Publish(request,output);const auto end=profile_clock::Now();
   static std::uint64_t batches{},planes{},pack_us{},dispatch_us{},publish_us{},pixels{};
   static auto window=start;
   ++batches;planes+=request.planes.size();pixels+=std::uint64_t(sprite_packet.width)*sprite_packet.height;
   pack_us+=profile_clock::ElapsedMicroseconds(start,packed);dispatch_us+=profile_clock::ElapsedMicroseconds(packed,dispatched);
   publish_us+=profile_clock::ElapsedMicroseconds(before_publish,end);
   if(profile_clock::HasElapsedMilliseconds(window,end,5000)){
    std::fprintf(stderr,"[CAMPAIGN_SPRITE_GPU] batches=%llu planes=%llu pixels=%llu pack_us=%llu dispatch_us=%llu publish_us=%llu\n",
        (unsigned long long)batches,(unsigned long long)planes,(unsigned long long)pixels,(unsigned long long)pack_us,(unsigned long long)dispatch_us,(unsigned long long)publish_us);
    window=end;batches=planes=pack_us=dispatch_us=publish_us=pixels=0;
   }
   return true;
  }catch(const std::exception& error){
   sprite_failed=true;std::fprintf(stderr,"[CAMPAIGN_RENDERER] GPU sprite batch disabled: %s\n",error.what());return false;
  }
 }
 bool DrawCampaignAlpha(const renderer::CampaignAlphaRequest& request) override {
  const auto mode=unsigned(request.mode);
  if(!campaign_gpu_alpha || mode>=alpha_failed.size() || alpha_failed[mode] || device.HasNativeFrame() || !renderer::LargeCampaignAlpha(request))return false;
  // Staged BGRA was slower than the original CPU blit on Switch OLED.
  const bool bgra=request.mode==renderer::CampaignAlphaMode::Bgra;
  if(bgra && (!device.MatchesCampaignFrame(request.destination,request.dest_width,request.dest_height,request.dest_pitch) ||
              (bgra_timing.samples>=3 && bgra_timing.gpu_us*10>=bgra_timing.cpu_us*9)))return false;
  try {
   const auto start=profile_clock::Now();
   if(!alpha_packet.Plan(request))return false;
   auto input=device.PrepareCampaignInput(alpha_packet.input_words);
   alpha_packet.Pack(request,input);
   const bool verify=alpha_validation_remaining[mode]!=0 && request.reference_draw;
   const auto preparation_us=profile_clock::ElapsedMicroseconds(start,profile_clock::Now());
   if(ComposeSharedFrame(alpha_packet,request,input,CampaignComputeProgram::Alpha,request.destination,request.dest_width,request.dest_height,
       {request.dest_pitch,request.dest_x,request.dest_y,request.width,request.height},verify,
       [&](void* reference){request.reference_draw(request,reference,alpha_packet.pairs*4);},bgra?&bgra_timing:nullptr)){
    if(bgra && verify){
     bgra_timing.gpu_us+=preparation_us;
     if(bgra_timing.samples==3)std::fprintf(stderr,"[CAMPAIGN_ALPHA_GPU] bgra_adaptive=%s cpu_us=%llu gpu_us=%llu\n",
        bgra_timing.gpu_us*10<bgra_timing.cpu_us*9?"gpu":"cpu",(unsigned long long)bgra_timing.cpu_us,(unsigned long long)bgra_timing.gpu_us);
    }
    if(verify){--alpha_validation_remaining[mode];std::fprintf(stderr,"[CAMPAIGN_ALPHA_GPU] mode=%u reference_match remaining=%u shared=1\n",mode,alpha_validation_remaining[mode]);}
    return true;
   }
   auto output=device.PrepareCampaignOutput(alpha_packet.OutputWords());
   alpha_packet.ReadDestination(request,output);
   std::vector<std::uint32_t> reference;
   if(verify){reference.resize(output.size());alpha_packet.ReadDestination(request,reference);}
   const auto packed=profile_clock::Now();
   device.DispatchCampaignAlpha(input,alpha_packet.pairs,alpha_packet.height);
   const auto dispatched=profile_clock::Now();
   if(verify){
    request.reference_draw(request,reference.data(),alpha_packet.pairs*4);
    if(!std::equal(reference.begin(),reference.end(),output.begin()))throw std::runtime_error("alpha compute RGB565 reference mismatch");
    --alpha_validation_remaining[mode];
    std::fprintf(stderr,"[CAMPAIGN_ALPHA_GPU] mode=%u reference_match remaining=%u\n",mode,alpha_validation_remaining[mode]);
   }
   const auto before_publish=profile_clock::Now();
   alpha_packet.Publish(request,output);
   const auto end=profile_clock::Now();
   struct Totals {std::uint64_t calls{},pack_us{},dispatch_us{},publish_us{},input_bytes{},output_bytes{},pixels{};};
   static std::array<Totals,3> totals{};
   static auto window=start;
   auto& t=totals[mode];++t.calls;
   t.pack_us+=profile_clock::ElapsedMicroseconds(start,packed);t.dispatch_us+=profile_clock::ElapsedMicroseconds(packed,dispatched);
   t.publish_us+=profile_clock::ElapsedMicroseconds(before_publish,end);t.input_bytes+=input.size_bytes();
   t.output_bytes+=output.size_bytes();t.pixels+=std::uint64_t(request.width)*request.height;
   if(profile_clock::HasElapsedMilliseconds(window,end,5000)){
    for(unsigned i=0;i<totals.size();++i){const auto& m=totals[i];if(!m.calls)continue;
     std::fprintf(stderr,"[CAMPAIGN_ALPHA_GPU] mode=%u calls=%llu pack_us=%llu dispatch_us=%llu publish_us=%llu input_bytes=%llu output_bytes=%llu pixels=%llu staging_bytes_avoided=%llu\n",
        i,(unsigned long long)m.calls,(unsigned long long)m.pack_us,(unsigned long long)m.dispatch_us,(unsigned long long)m.publish_us,
        (unsigned long long)m.input_bytes,(unsigned long long)m.output_bytes,(unsigned long long)m.pixels,
        (unsigned long long)(m.input_bytes+2*m.output_bytes));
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
   if(!planet_packet.Plan(request))return false;
   if(!planet_packet.OutputWords())return true;
   auto input=device.PrepareCampaignInput(planet_packet.input_words);
   if(!planet_packet.Pack(request,input))return false;
   const bool verify=planet_validation_remaining!=0 && request.reference_draw;
   if(ComposeSharedFrame(planet_packet,request,input,CampaignComputeProgram::Planet,request.pixels,request.width,request.height,
       {request.pitch,planet_packet.left,planet_packet.top,planet_packet.width,planet_packet.height},verify,
       [&](void* reference){request.reference_draw(request,reference,planet_packet.pairs*4,planet_packet.width,planet_packet.height,planet_packet.left,planet_packet.top);})){
    if(verify){--planet_validation_remaining;std::fprintf(stderr,"[CAMPAIGN_PLANET_GPU] reference_match remaining=%u shared=1\n",planet_validation_remaining);}
    return true;
   }
   auto output=device.PrepareCampaignOutput(planet_packet.OutputWords());
   planet_packet.ReadDestination(request,output);
   std::vector<std::uint32_t> reference;
   if(verify){reference.resize(output.size());planet_packet.ReadDestination(request,reference);}
   const auto packed=profile_clock::Now();
   device.DispatchCampaignPlanet(input,planet_packet.pairs,planet_packet.height);
   const auto dispatched=profile_clock::Now();
   if(verify){
    request.reference_draw(request,reference.data(),planet_packet.pairs*4,planet_packet.width,planet_packet.height,
        planet_packet.left,planet_packet.top);
    if(!std::equal(reference.begin(),reference.end(),output.begin()))throw std::runtime_error("planet compute RGB565 reference mismatch");
    --planet_validation_remaining;
    std::fprintf(stderr,"[CAMPAIGN_PLANET_GPU] reference_match remaining=%u verification_us=%llu\n",planet_validation_remaining,
        (unsigned long long)profile_clock::ElapsedMicroseconds(dispatched,profile_clock::Now()));
   }
   const auto before_publish=profile_clock::Now();
   planet_packet.Publish(request,output);
   const auto end=profile_clock::Now();
   static std::uint64_t calls{},pack_us{},dispatch_us{},publish_us{},input_bytes{},output_bytes{},pixels{};
   static auto window=start;
   ++calls;pack_us+=profile_clock::ElapsedMicroseconds(start,packed);dispatch_us+=profile_clock::ElapsedMicroseconds(packed,dispatched);
   publish_us+=profile_clock::ElapsedMicroseconds(before_publish,end);input_bytes+=input.size_bytes();
   output_bytes+=output.size_bytes();pixels+=std::uint64_t(planet_packet.width)*planet_packet.height;
   if(profile_clock::HasElapsedMilliseconds(window,end,5000)){
    std::fprintf(stderr,"[CAMPAIGN_PLANET_GPU] calls=%llu pack_us=%llu dispatch_us=%llu publish_us=%llu input_bytes=%llu output_bytes=%llu pixels=%llu staging_bytes_avoided=%llu\n",
        (unsigned long long)calls,(unsigned long long)pack_us,(unsigned long long)dispatch_us,(unsigned long long)publish_us,
        (unsigned long long)input_bytes,(unsigned long long)output_bytes,(unsigned long long)pixels,(unsigned long long)(input_bytes+2*output_bytes));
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
  if(device.MatchesCampaignFrame(pixels,width,height,pitch)){
   ++frame_direct_uploads;frame_direct_upload_bytes+=std::uint64_t(pitch)*height;
   if(frame_direct_uploads%120==0)std::fprintf(stderr,"[CAMPAIGN_FRAME_GPU] direct_uploads=%llu staging_bytes_avoided=%llu\n",
       (unsigned long long)frame_direct_uploads,(unsigned long long)frame_direct_upload_bytes);
  }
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
NativeRangersCanvas::NativeRangersCanvas(p::DekoDevice& device,bool arcade_gpu,bool campaign_gpu,bool alpha_gpu,bool sprites_gpu,bool frame_gpu,bool ui_gpu):impl_(std::make_unique<Impl>(device,arcade_gpu,campaign_gpu,alpha_gpu,sprites_gpu,frame_gpu,ui_gpu)){}
NativeRangersCanvas::~NativeRangersCanvas()=default;
}
