// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform_switch.hpp"
#include "../../switch/platform/clock.hpp"
#include "completed_block_pool.hpp"
#include "native_upload_reuse.hpp"
#include "native_display_owner.hpp"
#include "native_staging_binding.hpp"
#include "native_diagnostic_journal.hpp"
#include "native_frame_profiler.hpp"
#include "../deko/legacy_raster_viewport.hpp"
#include "../deko/legacy_polygon_mode.hpp"
#include "../deko/sampler_deko.hpp"
#include "../deko/stencil_deko.hpp"
#include <switch.h>
#include <deko3d.hpp>
#include <bit>
#include <limits>
#include <map>
#include <cstring>
#include "../deko/material_program.hpp"
#include "../deko/packed_vertex.hpp"
#include "../deko/material_fast_paths.hpp"
#include "../deko/texture_store.hpp"
#include "../deko/alpha_target.hpp"
#include "material_shaders.hpp"
#include "gamma_shaders.hpp"
#include "../deko/gamma_program.hpp"
#include "../deko/campaign_compute.hpp"
#include "staging_draw.hpp"
#include "native_device_state.hpp"
#include "native_presentation.hpp"
#include "native_reset_resources.hpp"
#include "native_draw_batch.hpp"
#include "native_deferred_batch.hpp"
#include "native_draw_visibility.hpp"
#include "native_early_submission.hpp"
#include "native_geometry_cache.hpp"
#include "native_uniform_cache.hpp"
#include "native_optimization_mask.hpp"
#include "native_resident_geometry.hpp"
#include "native_command_state_cache.hpp"
#include "native_draw_upload.hpp"
#include "native_gpu_upload_arena.hpp"
#include "native_descriptor_cache.hpp"
#include "native_weak_resource_cache.hpp"
#include "native_sampler_set_cache.hpp"
#include "native_image_set_cache.hpp"
#include "native_vertex_marks.hpp"
#include "native_vertex_scratch.hpp"
#include "native_target_owners.hpp"
#include "native_arena_preference.hpp"
#include "native_command_memory.hpp"
#include "applet_window_lifecycle.hpp"
#include "native_applet_message.hpp"
#include "applet_engine_events.hpp"
#include "native_input_switch.hpp"
#include <cstdio>
#include <atomic>
namespace {std::atomic<NWindow*> matrixgame_sdl_window{};}
// SDL2's Switch video TU references the SDK default-window accessor even when
// only audio is initialized. The two standalone link targets wrap that accessor
// to borrow the actual window owned below; no second SDK startup owner is linked.
extern "C" NWindow* __wrap_nwindowGetDefault(void){
    auto* window=matrixgame_sdl_window.load();
    if(!window)diagAbortWithResult(MAKERESULT(Module_Libnx,LibnxError_NotInitialized));
    return window;
}
namespace srhd_awa::matrixgame::platform3g {
namespace {
std::atomic<std::uint64_t> diagnostic_sdk_warnings{};
void DiagnosticSdkReport(void*,const char* context,DkResult result,const char* message)noexcept{
    if(result==DkResult_Success && diagnostic_sdk_warnings.fetch_add(1)>=32)return;
    char operation[97];std::snprintf(operation,sizeof(operation),"deko3d.%s",context?context:"unknown");
    diagnostic::Record(result==DkResult_Success?"warning":"sdk_error",operation,message?message:"",result);
    // Return to the SDK's existing policy. In debug SDK builds,
    // RaiseError invokes its original fatal handler if this callback returns.
}
struct NativeAttachment final:WindowAttachment {
    applet_window::Lifecycle& lifecycle;native_input::SwitchInput& input;native_cursor::Store& cursor;
    native_cursor::Store::State saved;bool live{true};
    NativeAttachment(applet_window::Lifecycle& value,native_input::SwitchInput& controls,native_cursor::Store& store)
        :lifecycle(value),input(controls),cursor(store),saved(store.Read()){
        input.Attach();try{lifecycle.Attach();}catch(...){input.Detach();throw;}
    }
    ~NativeAttachment(){Restore();}
    void Restore()noexcept override{if(live){const auto result=lifecycle.Detach();input.Detach();
        diagnostic::Record(result?"failed":"result","window.attachment.detach",{},result);
        try{cursor.Restore(saved);}catch(...){std::terminate();}live=false;
        if(result)std::fprintf(stderr,"applet visibility restore failed: 0x%08x\n",unsigned(result));}}
};
void CheckNx(Result result,const char* call){if(R_FAILED(result))throw DeviceError(call,static_cast<DeviceResult>(result));}
std::uint32_t AllocationSize(std::uint64_t bytes){
    if(!bytes || bytes>std::numeric_limits<std::uint32_t>::max()-(DK_MEMBLOCK_ALIGNMENT-1))throw std::length_error("deko allocation extent");
    return static_cast<std::uint32_t>((bytes+DK_MEMBLOCK_ALIGNMENT-1)&~std::uint64_t(DK_MEMBLOCK_ALIGNMENT-1));
}
}
// libnx applet notification hooks run synchronously on the message-pump thread.
// All provider operations, including any owner's pump, must use that thread.
static_assert(applet_window::MessageTimedOut==KERNELRESULT(TimedOut));
static_assert(applet_window::MessageQueueEmpty==MAKERESULT(128,3));
class NxAppletBackend final:public applet_window::Backend {
    AppletHookCookie cookie_{};
    inline static NxAppletBackend* owner_{};
    std::array<applet_window::Event,256> events_{};
    unsigned first_{},count_{};bool overflow_{},exit_{};
    static applet_window::Focus Focus(){
        switch(appletGetFocusState()){
        case AppletFocusState_InFocus:return applet_window::Focus::Foreground;
        case AppletFocusState_OutOfFocus:return applet_window::Focus::Unfocused;
        case AppletFocusState_Background:return applet_window::Focus::Background;
        default:throw std::runtime_error("invalid applet focus state");
        }
    }
    static void Hook(AppletHookType type,void* param)noexcept{
        auto& self=*static_cast<NxAppletBackend*>(param);
        if(type==AppletHookType_OnExitRequest)self.exit_=true;
        if(type!=AppletHookType_OnFocusState && type!=AppletHookType_OnExitRequest && type!=AppletHookType_OnResume)return;
        if(self.count_==self.events_.size()){self.overflow_=true;return;}
        const auto focus=appletGetFocusState();
        if(focus!=AppletFocusState_InFocus && focus!=AppletFocusState_OutOfFocus && focus!=AppletFocusState_Background){self.overflow_=true;return;}
        self.events_[(self.first_+self.count_)%self.events_.size()]={
            focus==AppletFocusState_InFocus?applet_window::Focus::Foreground:
            focus==AppletFocusState_OutOfFocus?applet_window::Focus::Unfocused:applet_window::Focus::Background,
            self.exit_,type==AppletHookType_OnResume};
        ++self.count_;
    }
public:
    void Start()override{
        if(owner_)throw std::logic_error("applet visibility already borrowed");
        if(!serviceIsActive(appletGetServiceSession_WindowController()) ||
           !serviceIsActive(appletGetServiceSession_CommonStateGetter()) || !appletGetAppletResourceUserId())
            throw Unsupported("live applet window/common-state services required");
        (void)Focus();first_=count_=0;overflow_=false;exit_=false;
        appletHook(&cookie_,Hook,this);owner_=this;
    }
    void Stop()noexcept override{if(owner_==this){appletUnhook(&cookie_);owner_=nullptr;}first_=count_=0;}
    applet_window::Event Read()override{return {Focus(),exit_};}
    bool Next(applet_window::Event& event)override{
        if(overflow_)throw std::runtime_error("applet notification queue overflow or invalid focus");
        if(count_){event=events_[first_];first_=(first_+1)%events_.size();--count_;return true;}
        const auto processed=applet_window::PollMessage(
            [](std::uint32_t* message){return appletGetMessage(message);},
            [](std::uint32_t message){return appletProcessMessage(message);});
        if(!processed)return false;
        if(!*processed)exit_=true;
        if(count_){event=events_[first_];first_=(first_+1)%events_.size();--count_;}
        else event=Read();
        return true;
    }
    void SetVisible(bool value)override{CheckNx(appletSetAppletWindowVisibility(value),"appletSetAppletWindowVisibility");}
    void Wait()override{
        if(count_ || overflow_)return;
        const auto result=eventWait(appletGetMessageEvent(),50'000'000);
        if(result!=KERNELRESULT(TimedOut))CheckNx(result,"applet message eventWait");
    }
    std::uint32_t RestoreVisible(bool value)noexcept override{return appletSetAppletWindowVisibility(value);}
};
struct SwitchWindow::LifecycleImpl {
    void* geometry_owner{};std::function<void(std::int32_t,std::int32_t)> resize;
    native_cursor::Store cursor;native_input::SwitchInput input{cursor};
    struct Events final:applet_window::Observer {
        native_input::SwitchInput& input;AppletEngineEvents engine;
        explicit Events(native_input::SwitchInput& value):input(value){}
        void FocusChanged(bool active)override{input.Focus(active);engine.FocusChanged(active);}
        void Resumed()override{input.Resumed();}
        void Exit()noexcept override{engine.Exit();}
    } events{input};
    NxAppletBackend backend;applet_window::Lifecycle session;
    explicit LifecycleImpl(bool visible):session(backend,events,visible){}
};
struct SwitchDisplay::Impl {
    struct Backend {
        ViDisplay display{};ViLayer layer{};NWindow window{};
        void InitializeService(){CheckNx(viInitialize(ViServiceType_Default),"viInitialize");}
        void OpenDisplay(){CheckNx(viOpenDefaultDisplay(&display),"viOpenDefaultDisplay(owner)");diagnostic::Record("ok","VI.owner.open_display");}
        void CreateLayer(){CheckNx(viCreateLayer(&display,&layer),"viCreateLayer");}
        void ConfigureLayer(){CheckNx(viSetLayerScalingMode(&layer,ViScalingMode_FitToLayer),"viSetLayerScalingMode");}
        void CreateWindow(){CheckNx(nwindowCreateFromLayer(&window,&layer),"nwindowCreateFromLayer");}
        void ConfigureWindow(){CheckNx(nwindowSetDimensions(&window,1280,720),"nwindowSetDimensions(initial)");}
        void CloseWindow()noexcept{nwindowClose(&window);diagnostic::Record("ok","VI.owner.close_window");}
        void CloseLayer()noexcept{const auto r=viCloseLayer(&layer);diagnostic::Record(r?"failed":"result","VI.owner.close_layer",{},r);}
        void CloseDisplay()noexcept{const auto r=viCloseDisplay(&display);diagnostic::Record(r?"failed":"result","VI.owner.close_display",{},r);}
        void ExitService()noexcept{viExit();diagnostic::Record("ok","VI.owner.exit_service");}
    } backend;
    NativeDisplayOwner<Backend> owner{backend};
};
SwitchDisplay::SwitchDisplay(){
    if(matrixgame_sdl_window.load())throw std::logic_error("standalone VI display owner already active");
    impl_=std::make_unique<Impl>();matrixgame_sdl_window.store(&impl_->backend.window);
}
SwitchDisplay::~SwitchDisplay(){matrixgame_sdl_window.store(nullptr);}
NWindow& SwitchDisplay::NativeWindow()const noexcept{return impl_->backend.window;}
SwitchWindow::SwitchWindow(NWindow& window,bool owner_visible):SwitchWindow(window,owner_visible,nullptr){}
SwitchWindow::SwitchWindow(NWindow& window,bool owner_visible,SwitchDisplay* display):window_(window),display_(display),lifecycle_(std::make_unique<LifecycleImpl>(owner_visible)){
    if(!nwindowIsValid(&window_))throw std::invalid_argument("invalid native libnx window");
    if(display_ && &display_->NativeWindow()!=&window_)throw std::invalid_argument("VI display/window binding mismatch");
    (void)ReadClientRect();
}
SwitchWindow::~SwitchWindow(){if(lifecycle_->session.Attached() || lifecycle_->geometry_owner)std::terminate();}
void* SwitchWindow::Identity()const noexcept{return &window_;}
WindowRect SwitchWindow::ReadClientRect(){
    u32 width{},height{};CheckNx(nwindowGetDimensions(&window_,&width,&height),"nwindowGetDimensions");
    if(!width || !height || width>32768 || height>32768)throw std::invalid_argument("native display extent");
    return {0,0,static_cast<std::int32_t>(width),static_cast<std::int32_t>(height)};
}
WindowRect SwitchWindow::ReadWindowRect(){return ReadClientRect();} // Borderless applet layer, no desktop decorations.
void SwitchWindow::BindGeometry(void* owner,std::function<void(std::int32_t,std::int32_t)> resize){
    if(!owner || !resize || lifecycle_->geometry_owner)throw std::logic_error("native geometry owner already present");
    lifecycle_->resize=std::move(resize);lifecycle_->geometry_owner=owner;
}
void SwitchWindow::UnbindGeometry(void* owner)noexcept{if(lifecycle_->geometry_owner==owner){lifecycle_->resize={};lifecycle_->geometry_owner=nullptr;}}
void SwitchWindow::ResizeOuter(std::int32_t width,std::int32_t height){
    if(width<=0 || height<=0 || width>8192 || height>8192)throw std::invalid_argument("native window resize extent");
    if(!lifecycle_->resize)throw Unsupported("native window resize requires owned presentation");
    lifecycle_->resize(width,height); // ReadClientRect reflects committed actual buffer geometry.
}
void SwitchWindow::SetFullscreenStyle(){
    if(!lifecycle_->geometry_owner)throw Unsupported("native fullscreen requires owned presentation");
    lifecycle_->session.Show(true);CheckNx(nwindowSetCrop(&window_,0,0,0,0),"native fullscreen layer crop");
}
void SwitchWindow::MoveFullscreen(std::int32_t width,std::int32_t height){ResizeOuter(width,height);}
std::unique_ptr<WindowAttachment> SwitchWindow::AttachNative(){return std::make_unique<NativeAttachment>(lifecycle_->session,lifecycle_->input,lifecycle_->cursor);}
std::unique_ptr<WindowAttachment> SwitchWindow::Attach(MessageHandler){throw Unsupported("Switch does not install Win32 message hooks");}
void SwitchWindow::Show(Visibility value){lifecycle_->session.Show(value!=Visibility::Minimized);}
void SwitchWindow::Update(){lifecycle_->session.Update();const auto r=ReadClientRect();lifecycle_->input.Poll(r.right,r.bottom,Drawable());}
void SwitchWindow::WaitForDrawable(){lifecycle_->session.WaitForDrawable();const auto r=ReadClientRect();lifecycle_->input.Poll(r.right,r.bottom,Drawable());}
void SwitchWindow::WarpInputCursor(int x,int y){const auto r=ReadClientRect();lifecycle_->input.Warp(x,y,r.right,r.bottom);}
bool SwitchWindow::SampleRobotAimForDisplay(int& x,int& y){
    const auto r=ReadClientRect();
    return lifecycle_->input.SampleRobotAimForDisplay(r.right,r.bottom,Drawable(),x,y);
}
void SwitchWindow::CancelHeldInput(){lifecycle_->input.CancelHeldInput();}
void SwitchWindow::SetWaitCheckpoint(std::function<void()> checkpoint){lifecycle_->session.SetWaitCheckpoint(std::move(checkpoint));}
bool SwitchWindow::Drawable()const noexcept{return lifecycle_->session.Drawable();}
std::uint32_t SwitchWindow::LastVisibilityRestoreResult()const noexcept{return lifecycle_->session.RestoreResult();}
CursorHandle SwitchWindow::ExchangeCursor(CursorHandle value){return {lifecycle_->cursor.Exchange(value.value)};}
CursorHandle SwitchWindow::ReadCursor(){return {lifecycle_->cursor.Read().selected};}
void SwitchWindow::DestroyCursorIcon(IconHandle value){lifecycle_->cursor.Destroy(value.value);}
native_cursor::Store& SwitchWindow::CursorStore(){return lifecycle_->cursor;}
void SwitchWindow::ClientPointToScreen(Base::CPoint& point){
    // A real NWindow layer is borderless and fills this coordinate domain.
    // Query the live geometry; there is no desktop non-client origin on VI.
    const auto rect=ReadWindowRect();point.x+=rect.left;point.y+=rect.top;
}
void SwitchWindow::ClipCursorToWindow(){
    const auto rect=ReadClientRect();lifecycle_->input.ConstrainToExtent(rect.right,rect.bottom);
}
void SwitchWindow::ReleaseCursor(){throw Unsupported("Switch has no borrowed Win32 cursor clipping");}
std::intptr_t SwitchWindow::DefaultMessage(std::uint32_t,std::uintptr_t,std::intptr_t){throw Unsupported("Switch has no Win32 default message procedure");}
struct DekoDevice::Impl: presentation::Driver {
    SwitchWindow& window;
    dk::UniqueDevice device;
    std::unique_ptr<CampaignCompute> campaign_compute;
    dk::UniqueQueue queue;
    WindowRect extent,baseline_extent;
    std::uint32_t baseline_interval{};BqRect baseline_crop{};
    // The original backbuffer is sampled without modification. Separate
    // swapchain images receive the display LUT; cache/readback stays pre-gamma.
    struct DisplayImages {dk::UniqueMemBlock color_memory[3],scene_memory[3],depth_memory;dk::Image color[3],scene[3],depth;unsigned count{};};
    struct TargetSet final:presentation::Targets {
        std::shared_ptr<DisplayImages> images=std::make_shared<DisplayImages>();dk::UniqueSwapchain swapchain;
        NativeGammaPackets<DekoGammaProgram::Packet,3> gamma_packets;
        std::shared_ptr<native_surfaces::Surface> color_surface,depth_surface;
        std::shared_ptr<NativeRenderState> defaults;
        explicit TargetSet(const Presentation& p):Targets(p),defaults(std::make_shared<NativeRenderState>()){
            defaults->vertex.Viewport({0,0,p.BackBufferWidth,p.BackBufferHeight,0,1});
        }
    };
    presentation::Transaction presentation_state{*this};
    std::shared_ptr<presentation::Lifetime> lifetime=std::make_shared<presentation::Lifetime>(presentation::Lifetime{&presentation_state});
    TargetSet& Targets(){auto* p=presentation_state.Active();if(!p)throw Unsupported("native presentation unavailable");return *static_cast<TargetSet*>(const_cast<presentation::Targets*>(p));}
    bool completion_failed{};
    bool Healthy()const noexcept override{return queue && !completion_failed && !dkQueueIsInErrorState(queue);}
    bool Busy()const noexcept override{return bool(frame) || image_slot>=0;}
    bool DefaultResourcesLive()const noexcept override{
        return DefaultResourcesBlockReset(state,texture_session.get(),surface_session.get());
    }
    bool ResetInPlace(presentation::Targets& value,const Presentation& planned)override{
        auto& active=static_cast<TargetSet&>(value);
        auto defaults=std::make_shared<NativeRenderState>();
        defaults->vertex.Viewport({0,0,planned.BackBufferWidth,planned.BackBufferHeight,0,1});
        auto [color,depth]=MakePresentationSurfaces(active.images,planned);
        Quiesce();
        const auto swap_interval=[](const Presentation& p){
            return p.PresentationInterval==0x80000000u?0u:1u;
        };
        if(swap_interval(value.value)!=swap_interval(planned))
            CheckNx(nwindowSetSwapInterval(&window.NativeWindow(),swap_interval(planned)),"native swap interval");
        screenshot_frame.Invalidate();
        early_submission.Reset();
        value.value=planned;
        state.ResetPrepared(std::move(defaults),state.Outstanding()!=0);
        surface_session->Presentation(std::move(color),std::move(depth));
        std::fprintf(stderr,"[MATRIX_PRESENT] preserved scanout %ux%u buffers=%u\n",
            planned.BackBufferWidth,planned.BackBufferHeight,planned.BackBufferCount);
        return true;
    }
    std::unique_ptr<presentation::Targets> Allocate(const Presentation& p)override{
        auto next=std::make_unique<TargetSet>(p);dk::ImageLayout color_layout,depth_layout;
        const auto color_format=p.BackBufferFormat==PixelFormat::Rgb565?DkImageFormat_BGR565_Unorm:p.BackBufferFormat==PixelFormat::Xrgb8?DkImageFormat_RGBX8_Unorm:DkImageFormat_RGBA8_Unorm;
        const auto depth_format=p.AutoDepthStencilFormat==PixelFormat::Depth16?DkImageFormat_Z16:p.AutoDepthStencilFormat==PixelFormat::Depth24?DkImageFormat_Z24X8:DkImageFormat_Z24S8;
        dk::ImageLayoutMaker{device}.setFlags(DkImageFlags_UsageRender|DkImageFlags_UsagePresent).setFormat(color_format)
            .setDimensions(p.BackBufferWidth,p.BackBufferHeight).initialize(color_layout);
        dk::ImageLayoutMaker{device}.setFlags(DkImageFlags_UsageRender).setFormat(depth_format)
            .setDimensions(p.BackBufferWidth,p.BackBufferHeight).initialize(depth_layout);
        const auto color_bytes=AllocationSize(color_layout.getSize()),depth_bytes=AllocationSize(depth_layout.getSize());
        diagnostic::Metric("image_width",p.BackBufferWidth);diagnostic::Metric("image_height",p.BackBufferHeight);
        diagnostic::Metric("color_image_bytes",color_layout.getSize());diagnostic::Metric("color_image_alignment",color_layout.getAlignment());
        diagnostic::Metric("depth_image_bytes",depth_layout.getSize());diagnostic::Metric("depth_image_alignment",depth_layout.getAlignment());
        diagnostic::Operation image_trace("GPU.color_depth_allocation");
        if(std::uint64_t(color_bytes)*p.BackBufferCount*2+depth_bytes>256*1024*1024)throw std::bad_alloc();
        for(unsigned i=0;i<p.BackBufferCount;++i){next->images->color_memory[i]=dk::MemBlockMaker{device,color_bytes}.setFlags(DkMemBlockFlags_GpuCached|DkMemBlockFlags_Image).create();
            if(!next->images->color_memory[i])throw std::bad_alloc();next->images->color[i].initialize(color_layout,next->images->color_memory[i],0);
            next->images->scene_memory[i]=dk::MemBlockMaker{device,color_bytes}.setFlags(DkMemBlockFlags_GpuCached|DkMemBlockFlags_Image).create();
            if(!next->images->scene_memory[i])throw std::bad_alloc();next->images->scene[i].initialize(color_layout,next->images->scene_memory[i],0);}
        next->images->depth_memory=dk::MemBlockMaker{device,depth_bytes}.setFlags(DkMemBlockFlags_GpuCached|DkMemBlockFlags_Image).create();
        if(!next->images->depth_memory)throw std::bad_alloc();next->images->depth.initialize(depth_layout,next->images->depth_memory,0);next->images->count=p.BackBufferCount;
        auto [color,depth]=MakePresentationSurfaces(next->images,p);
        next->color_surface=std::move(color);next->depth_surface=std::move(depth);return next;
    }
    void Quiesce()override{
        if(Busy())throw std::logic_error("native Reset during acquired frame/scene/submission");
        if(!Healthy())throw Unsupported("native Reset on failed queue");
        {ProfileScope wait(diagnostics.reset_gpu_wait);queue.waitIdle();}
        if(!Healthy())throw Unsupported("native Reset queue completion failed");ReleaseCompleted();batch.Retired();
    }
    void Attach(presentation::Targets& value)override{
        diagnostic::Operation trace("GPU.swapchain_attach");
        auto& next=static_cast<TargetSet&>(value);const DkImage* images[]{&next.images->color[0],&next.images->color[1],&next.images->color[2]};
        next.swapchain=dk::SwapchainMaker{device,&window.NativeWindow(),images,next.value.BackBufferCount}.create();
        if(!next.swapchain)throw std::runtime_error("native swapchain recreation failed");
        CheckNx(nwindowSetSwapInterval(&window.NativeWindow(),next.value.PresentationInterval==0x80000000u?0u:1u),"native swap interval");
        CheckNx(nwindowSetCrop(&window.NativeWindow(),0,0,0,0),"native presentation full crop");
    }
    void Detach(presentation::Targets& value)override{
        screenshot_frame.Invalidate();
        auto& old=static_cast<TargetSet&>(value);old.swapchain=nullptr;
        // SDK destruction releases buffers too, but discards the Result. Check
        // explicitly so a failed IPC is never converted into Reset success.
        CheckNx(nwindowReleaseBuffers(&window.NativeWindow()),"native release presentation buffers");
    }
    void Commit(presentation::Targets& value)noexcept override{
        auto& next=static_cast<TargetSet&>(value);extent={0,0,int(next.value.BackBufferWidth),int(next.value.BackBufferHeight)};
        early_submission.Reset();
        state.ResetPrepared(std::move(next.defaults),state.Outstanding()!=0);
        surface_session->Presentation(std::move(next.color_surface),std::move(next.depth_surface));
    }

    // Retain both the first submission and the larger continuation arena.
    CompletedBlockPool<dk::UniqueMemBlock> completed_blocks{NativeArenaLargeBytes+NativeArenaBattleBytes};
    std::unique_ptr<materials::DekoCombinerProgram> programs;
    std::unique_ptr<DekoGammaProgram> gamma_program;
    NativeGammaStore gamma;
    native_form::ScreenshotFrame screenshot_frame;
    DekoGammaProgram::Packet gamma_packet;
    NativeEarlySubmission early_submission;
    std::uint64_t visible_frame_draws{};
    NativeStateStore state;
    std::unique_ptr<native_texture::DekoTextureStore> texture_store;
    std::shared_ptr<native_texture::Session> texture_session;
    std::shared_ptr<native_surfaces::Session> surface_session=std::make_shared<native_surfaces::Session>();
    struct SurfaceResource final:native_surfaces::Resource {
        std::shared_ptr<DisplayImages> display;std::shared_ptr<native_texture::DekoTextureStore::ResidentImage> allocation;bool depth{};
        std::shared_ptr<native_texture::Texture> texture;unsigned level{};
        const std::shared_ptr<native_texture::Texture>* ResetTextureReference()const noexcept override{return &texture;}
        std::shared_ptr<native_texture::DekoTextureStore::ResidentImage> Resolve()const{if(!texture)return allocation;auto image=std::dynamic_pointer_cast<native_texture::DekoTextureStore::ResidentImage>(native_texture::Resident(texture));if(!image)throw std::invalid_argument("foreign texture image backend");return image;}
        const dk::Image& Image(int slot)const{if(texture || allocation)return Resolve()->image;if(!display)throw Unsupported("offscreen image expired");if(depth)return display->depth;if(slot<0 || unsigned(slot)>=display->count)throw std::logic_error("primary surface requires acquired display image");return display->scene[slot];}
    };
    using SurfacePair=std::pair<std::shared_ptr<native_surfaces::Surface>,std::shared_ptr<native_surfaces::Surface>>;
    SurfacePair MakePresentationSurfaces(const std::shared_ptr<DisplayImages>& images,const Presentation& p){
        auto color=std::make_shared<SurfaceResource>();color->display=images;
        auto depth=std::make_shared<SurfaceResource>();depth->display=images;depth->depth=true;
        return {surface_session->Make({unsigned(p.BackBufferFormat),0,0,p.BackBufferWidth,p.BackBufferHeight},false,false,true,color),
            surface_session->Make({unsigned(p.AutoDepthStencilFormat),0,0,p.BackBufferWidth,p.BackBufferHeight},true,false,true,depth)};
    }
    std::shared_ptr<debug_font::native::Session> font_session;
    struct FontAtlas final:debug_font::native::Atlas {std::shared_ptr<native_texture::Texture> texture;};
    std::shared_ptr<const native_cursor::Icon> cursor_icon;
    std::shared_ptr<native_texture::Texture> cursor_texture;
    dk::UniqueMemBlock command_discard;
    struct DrawPacket {
        NativeDrawUpload upload;
        std::array<std::shared_ptr<native_texture::Image>,8> images;
        materials::DekoCombinerProgram::Binding material;
        DkGpuAddr sampler_address{DK_GPU_ADDR_INVALID};
        DkGpuAddr image_address{DK_GPU_ADDR_INVALID};
    };
    struct BatchStorage {
        dk::UniqueMemBlock command_memory;
        // Each published descriptor set pins its images until this list retires.
        std::vector<NativeImageSetCache<native_texture::Image,8>::Images> draw_images;
        NativeGpuUploadArena<dk::UniqueMemBlock> upload_arena;
        std::vector<std::shared_ptr<native_surfaces::Surface>> surface_packets;
        std::vector<std::shared_ptr<native_texture::Image>> target_images;
    };
    std::unique_ptr<BatchStorage> current=std::make_unique<BatchStorage>();
    NativeDeferredBatch<std::unique_ptr<BatchStorage>> deferred;
    dk::Fence deferred_fence;
    struct CommandDriver {
        using Command=DkCmdBuf;using Block=dk::UniqueMemBlock;Impl& self;
        Block Allocate(std::uint32_t bytes){return self.Allocate(bytes,BlockKind::CommandSpill);}
        void Attach(Command command,const Block& block,std::uint32_t bytes)noexcept{dkCmdBufAddMemory(command,block,0,bytes);}
        void AttachDiscard(Command command)noexcept{dkCmdBufAddMemory(command,self.command_discard,0,NativeCommandMemory<CommandDriver>::QuotaBytes);}
        [[noreturn]] void RejectRequest(std::uint64_t minimum)noexcept{
            std::fprintf(stderr,"native SDK command request exceeds complete command quota: %llu\n",static_cast<unsigned long long>(minimum));std::terminate();
        }
    };
    NativeCommandMemory<CommandDriver> command_pages{CommandDriver{*this}};
    // Constructor unwind skips ~Impl: destroy the recorder before every page
    // it can reference, including persistent base/discard and dynamic spills.
    dk::UniqueCmdBuf commands;
    static_assert(NativeCommandMemory<CommandDriver>::Alignment==DK_MEMBLOCK_ALIGNMENT);
    static_assert(NativeCommandMemory<CommandDriver>::Alignment%DK_CMDMEM_ALIGNMENT==0);
    static void RefillCommands(void* context,DkCmdBuf command,std::size_t minimum)noexcept{
        static_cast<Impl*>(context)->command_pages.Refill(command,minimum);
    }
    NativeDrawBatch batch{2048,NativeDrawBatch::ByteLimit};
    NativeArenaPreference arena_preference;
    NativeVertexScratch<materials::Vertex> vertex_scratch;
    NativeVertexScratch<std::uint64_t> vertex_marks_scratch;
    NativeSamplerSetCache sampler_set_cache;
    NativeImageSetCache<native_texture::Image,8> image_set_cache;
    NativeDescriptorCache<std::array<std::uint32_t,8>,dk::SamplerDescriptor,8> sampler_cache;
    NativeWeakResourceCache<native_texture::Image,dk::ImageDescriptor,8> image_descriptor_cache;
    NativeCommandStateCache draw_command_state;
    NativeDrawVisibility draw_visibility;
    std::unique_ptr<NativeGeometryCache> indexed_geometry;
    std::unique_ptr<NativeResidentGeometry<dk::UniqueMemBlock>> resident_geometry;
    bool tried_resident_geometry{};
    std::unique_ptr<NativeDecodedGeometryCache<materials::Vertex>> decoded_geometry;
    bool tried_decoded_geometry{};
    bool tried_geometry_cache{};
    NativeUniformCache<materials::uniform_packet::Fragment> fragment_uniforms;
    NativeUniformCache<materials::VertexUniforms> vertex_uniforms;
    bool draw_drain_sdk_flush{};
#if defined(SRHD_PRODUCT_RENDERER)
    NativeOptimizationMask optimization_mask{0};
#elif defined(MATRIXGAME_INTEGRATED_OPTIMIZATION_PRESET)
    NativeOptimizationMask optimization_mask{MATRIXGAME_INTEGRATED_OPTIMIZATION_PRESET};
#else
    NativeOptimizationMask optimization_mask{7};
#endif
    int image_slot{-1};NativeFrameScope frame;bool recording{},first_draw_batch{};
    static constexpr unsigned command_bytes=NativeCommandMemory<CommandDriver>::BaseBytes,frame_budget=NativeDrawBatch::ByteLimit;
    DekoDevice::DiagnosticCounters diagnostics;
    DekoDevice::PrimaryReadback primary_readback;
    DekoDevice::PrimaryReadback presentation_readback;
    DekoDevice::BlockBucket& BlockStats(BlockKind kind,std::uint64_t bytes)noexcept{
        unsigned bucket=0;
        while(bucket<BlockBucketLimits.size() && bytes>BlockBucketLimits[bucket])++bucket;
        return diagnostics.blocks[unsigned(kind)][bucket];
    }
    dk::UniqueMemBlock CreateBlock(std::uint32_t size,DekoDevice::BlockBucket& stats){
        ProfileScope timing(diagnostics.block_create,&stats.create);
        auto value=dk::MemBlockMaker{device,size}.setFlags(DkMemBlockFlags_CpuUncached|DkMemBlockFlags_GpuCached).create();
        if(!value)throw std::bad_alloc();
        ++diagnostics.buffer_allocations;
        diagnostics.buffer_bytes_total+=size;
        return value;
    }
    dk::UniqueMemBlock Allocate(std::uint64_t bytes,BlockKind kind=BlockKind::CommandFixed){
        const auto size=AllocationSize(bytes);
        auto& stats=BlockStats(kind,size);
        ++stats.requests;
        stats.requested_bytes+=size;
        auto block=CreateBlock(size,stats);
        stats.reserved_bytes+=size;
        return std::move(block);
    }
    dk::UniqueMemBlock DrawMemory(std::uint64_t bytes,std::uint64_t maximum){
        const auto size=AllocationSize(bytes);
        auto& stats=BlockStats(BlockKind::Draw,size);
        ++stats.requests;
        stats.requested_bytes+=size;
        auto block=completed_blocks.TakeAtLeast(size,maximum);
        if(block){
            ++stats.hits;
            stats.reserved_bytes+=maximum; // Selected exact capacity was planned before this take.
            return std::move(block);
        }
        if(size>completed_blocks.Limit())++stats.miss_over_pool_budget;
        else if(completed_blocks.BestFitSize(size,UINT64_MAX))++stats.miss_above_reuse_limit;
        else ++stats.miss_no_fit;
        block=CreateBlock(size,stats);
        stats.reserved_bytes+=size;
        return std::move(block);
    }
    bool presenting{};const dk::Image* bound_color{};const dk::Image* bound_depth{};
    NativePrimaryTargetBinding primary_target_binding;
    bool WaitForIdle()noexcept{
        if(!Healthy())return false;
        if(!deferred.Pending()){
            queue.waitIdle();
            return Healthy();
        }
        // For experimental submissions require the SDK fence result as well
        // as queue health before reusing either slot. The SDK waitIdle is void.
        dk::Fence completion;
        queue.signalFence(completion,true);
        queue.flush();
        constexpr std::int64_t completion_timeout_ns=5'000'000'000;
        if(!Healthy() || completion.wait(completion_timeout_ns)!=DkResult_Success)completion_failed=true;
        return Healthy();
    }
    enum class FrameEntry {Normal, CanvasUploadCompleted};
    void StartRecording(FrameEntry entry=FrameEntry::Normal){
        if(!Healthy())throw Unsupported("native render queue lost");
        if(recording){command_pages.Check();return;}
        if(!frame){
            if(entry==FrameEntry::Normal){
                window.WaitForDrawable();
                ProfileScope wait(diagnostics.acquire_gpu_wait);
                queue.waitIdle();
            }
            if(!Healthy())throw Unsupported("native render queue completion failed");
            ReleaseCompleted();batch.Retired();screenshot_frame.Invalidate();frame.Acquire();state.Frame(true);
            first_draw_batch=true;visible_frame_draws=0;early_submission.BeginFrame();
        }
        command_pages.Retire([&]()noexcept{commands.clear();commands.addMemory(current->command_memory,0,command_bytes);});draw_command_state.Invalidate();bound_color=bound_depth=nullptr;primary_target_binding.Invalidate();recording=true;
    }
    void AcquirePrimary(){
        if(image_slot>=0)return;if(!presentation_state.Ready())throw Unsupported("native presentation requires successful Reset");
        // StartRecording pumps focus before opening the frame. Pumping again
        // here would reenter original resource teardown/minimap readback inside it.
        // Process newly queued events at the next idle frame boundary instead.
        frame.RequireBatch();const auto size=window.ReadClientRect();
        if(size.right!=extent.right || size.bottom!=extent.bottom)throw Unsupported("native drawable extent changed; recreation required");
        image_slot=queue.acquireImage(Targets().swapchain);if(image_slot<0 || unsigned(image_slot)>=Targets().value.BackBufferCount)throw std::runtime_error("native swapchain acquire failed");
    }
    void BindTargets(bool primary=false){
        StartRecording();
        if((optimization_mask&CachedPrimaryTargets) && surface_session->live){
            const auto* color=(primary?surface_session->primary_color:surface_session->color).get();
            const auto* depth=(primary?surface_session->primary_depth:surface_session->depth).get();
            if(primary_target_binding.Matches(color,depth,image_slot) &&
               color==surface_session->primary_color.get() && depth==surface_session->primary_depth.get() &&
               !color->locked && !depth->locked){
                ++diagnostics.primary_target_fast_hits;
                return;
            }
        }
        if(!primary)surface_session->RequireDraw();
        auto color=primary?surface_session->primary_color:surface_session->color;
        auto depth=primary?surface_session->primary_depth:surface_session->depth;
        if(!color || !color->resource)throw Unsupported("native color target expired");auto c=std::dynamic_pointer_cast<SurfaceResource>(color->resource);auto d=depth?std::dynamic_pointer_cast<SurfaceResource>(depth->resource):nullptr;
        if(!c || (depth && !d))throw std::invalid_argument("native target belongs to another GPU backend");if(c->display)AcquirePrimary();
        auto ci_owner=c->Resolve();auto di_owner=d?d->Resolve():nullptr;
        const auto* ci=(optimization_mask&ReuseTargetImages) && ci_owner?&ci_owner->image:&c->Image(image_slot);
        const auto* di=(optimization_mask&ReuseTargetImages) && di_owner?&di_owner->image:(d?&d->Image(image_slot):nullptr);
        if(bound_color==ci && bound_depth==di)return;
        primary_target_binding.Invalidate();
        ReserveTargetOwners(current->target_images,optimization_mask&ReserveCommandOwners);if(ci_owner)current->target_images.push_back(ci_owner);if(di_owner)current->target_images.push_back(di_owner);
        ReserveTargetOwners(current->surface_packets,optimization_mask&ReserveCommandOwners);current->surface_packets.push_back(color);if(depth)current->surface_packets.push_back(depth);
        dk::ImageView cv{*ci};commands.barrier(DkBarrier_Full,DkInvalidateFlags_Image|DkInvalidateFlags_L2Cache);
        if(di){dk::ImageView dv{*di};commands.bindRenderTargets(&cv,&dv);}else commands.bindRenderTargets(&cv,nullptr);bound_color=ci;bound_depth=di;
        const std::array<unsigned,4> full_scissor{0,0,color->desc.Width,color->desc.Height};
        commands.setScissors(0,{{0,0,full_scissor[2],full_scissor[3]}});
        command_pages.Check();
        if(optimization_mask&CachedPrimaryTargets)draw_command_state.ScissorBound(full_scissor);
        else draw_command_state.InvalidateScissor();
        // Presentation surfaces have immutable backing for the acquired slot.
        // A texture-backed target can replace its resident image between draws.
        if((optimization_mask&CachedPrimaryTargets) && c->display && d && d->display==c->display &&
           !c->texture && !d->texture && color==surface_session->primary_color && depth==surface_session->primary_depth)
            primary_target_binding.Bound(color.get(),depth.get(),image_slot);
    }
    DkCmdList FinishBatch(){
        if(!recording)throw std::logic_error("native batch submission without recording");
        command_pages.Check();
        commands.barrier(DkBarrier_Full,DkInvalidateFlags_Image|DkInvalidateFlags_L2Cache);
        return command_pages.FinishForSubmission([&]{return commands.finishList();});
    }
    void SubmitAndWait(BatchWaitCause cause,DkCmdList list){
        queue.submitCommands(list);++diagnostics.queue_submissions;
        // deko3d waitIdle enqueues a fence, flushes the queue, then waits for
        // the fence. A separate flush here can submit the same batch in two
        // kickoffs. Leave command and packet ownership with this batch.
        if(image_slot>=0 && !UseSdkFlushForDrawLimit(draw_drain_sdk_flush,cause)){
            queue.flush();++diagnostics.batch_explicit_flush_calls;
        }
        ProfileScope wait(diagnostics.batch_gpu_wait);
        const bool completed=WaitForIdle();
        diagnostics.batch_wait_by_cause[unsigned(cause)].Record(
            wait.Stop(),batch.Draws(),batch.Bytes(),command_pages.Bytes(),command_pages.Pages());
        if(!completed){diagnostic::Record("sdk_error","GPU.batch_submit_wait","native draw batch queue completion failed");throw Unsupported("native draw batch queue completion failed");}
    }
    void SubmitAndWait(BatchWaitCause cause){
        ProfileScope timing(diagnostics.batch_wait);
        SubmitAndWait(cause,FinishBatch());
    }
    void RecycleBatch(BatchStorage& storage)noexcept{
        completed_blocks.Put(storage.upload_arena.Retire());
        diagnostics.max_pool_bytes=std::max(diagnostics.max_pool_bytes,std::uint64_t(completed_blocks.Bytes()));
        diagnostics.max_pool_blocks=std::max(diagnostics.max_pool_blocks,std::uint64_t(completed_blocks.Size()));
        storage.draw_images.clear();storage.surface_packets.clear();storage.target_images.clear();
    }
    void ReleaseDeferred()noexcept{
        deferred.RetireCompleted([this](std::unique_ptr<BatchStorage>& storage)noexcept{RecycleBatch(*storage);});
    }
    void ResetRecording()noexcept{
        command_pages.Retire([&]()noexcept{if(commands){commands.clear();commands.addMemory(current->command_memory,0,command_bytes);}});
        recording=false;bound_color=bound_depth=nullptr;primary_target_binding.Invalidate();
        sampler_set_cache.Invalidate();image_set_cache.Invalidate();
        fragment_uniforms.Invalidate();vertex_uniforms.Invalidate();
        if(indexed_geometry)indexed_geometry->Invalidate();
        draw_visibility.Reset();
    }
    void ReleaseCompleted()noexcept{
        ResetRecording();
        RecycleBatch(*current);ReleaseDeferred();
        gamma_packet={};
    }
    void WaitDeferred(){
        if(!deferred.Pending())return;
        if(!Healthy())throw Unsupported("native deferred batch queue lost");
        auto result=deferred_fence.wait(0);
        if(result==DkResult_Timeout){
            ProfileScope wait(diagnostics.deferred_gpu_wait);
            result=deferred_fence.wait(5'000'000'000);
        }
        if(result!=DkResult_Success || !Healthy()){
            completion_failed=true;
            throw Unsupported("native deferred batch completion failed");
        }
        ReleaseDeferred();
    }
    bool TryDeferBatch(BatchWaitCause cause,bool opportunistic=false){
        // A visible-frame limit can overlap CPU recording with GPU execution.
        // Keep command spills, oversized uploads and transfer paths synchronous.
        const auto capacity_limit=(optimization_mask&UseBattleArenaLimit)?NativeArenaBattleBytes:NativeArenaLargeBytes;
        if(!(optimization_mask&DrawLimitSdkFlush) || !UseSdkFlushForDrawLimit(draw_drain_sdk_flush,cause)
            || command_pages.Pages() || current->upload_arena.Capacity()>capacity_limit)return false;
        if(opportunistic && deferred.Pending())return false;
        WaitDeferred();
        try{
            if(!deferred.PrepareSpare([&](std::unique_ptr<BatchStorage>& spare){
                if(!spare)spare=std::make_unique<BatchStorage>();
                if(!spare->command_memory)spare->command_memory=Allocate(command_bytes);
                return bool(spare->command_memory);
            }))return false;
        }catch(const std::bad_alloc&){
            return false;
        }
        ProfileScope timing(diagnostics.batch_wait);
        const auto list=FinishBatch();
        // The final barrier can itself cross a page boundary.
        if(command_pages.Pages()){
            SubmitAndWait(cause,list);
            ReleaseCompleted();
            batch.Retired();
            return true;
        }
        deferred.SubmitBatch(current,[&]{
            queue.submitCommands(list);++diagnostics.queue_submissions;
            if(!Healthy())throw Unsupported("native deferred batch submission failed");
            queue.signalFence(deferred_fence,true);
            queue.flush();
            if(!Healthy())throw Unsupported("native deferred batch flush failed");
        });
        ResetRecording();
        batch.Retired();
        ++diagnostics.deferred_submissions;
        return true;
    }
    auto* DecodedGeometry()noexcept{
        if(!(optimization_mask&CacheVertexProcessing))return static_cast<NativeDecodedGeometryCache<materials::Vertex>*>(nullptr);
        if(!tried_decoded_geometry){
            tried_decoded_geometry=true;
            decoded_geometry.reset(new(std::nothrow) NativeDecodedGeometryCache<materials::Vertex>(
                optimization_mask&ReuseDecodedVertexRanges,optimization_mask&AssociativeDecodedGeometry));
        }
        return decoded_geometry.get();
    }
    void DrainBatch(BatchWaitCause cause){
        frame.RequireBatch();
        if(!TryDeferBatch(cause))DrainNativeDrawBatch(frame,batch,*this,cause);
        first_draw_batch=false;
        ++diagnostics.batch_drains;
    }
    void FlushRecording(BatchWaitCause cause){
        if(frame)frame.RequirePresent();if(recording)DrainBatch(cause);else WaitDeferred();
        if(image_slot<0){frame.Abort();state.Frame(false);}
    }
    void SurfaceCallbacks(){
        surface_session->textures=texture_session;
        surface_session->import_texture=[](const std::shared_ptr<native_texture::Texture>& texture,unsigned level){auto r=std::make_shared<SurfaceResource>();r->texture=texture;r->level=level;(void)r->Resolve();return r;};
        surface_session->viewport=[this](const VideoViewport& v){state.Edit().vertex.Viewport(v);};
        surface_session->allocate=[this](const offscreen::SurfaceDesc& d,bool depth){if(!Healthy())throw Unsupported("native offscreen allocation on lost queue");auto resource=std::make_shared<SurfaceResource>();resource->depth=depth;resource->allocation=texture_store->AllocateTarget(d.Width,d.Height,d.Format);return resource;};
        surface_session->read=[this](const std::shared_ptr<native_surfaces::Surface>& s){
            FlushRecording(BatchWaitCause::Readback);auto r=std::dynamic_pointer_cast<SurfaceResource>(s->resource);if(!r || r->depth)throw std::invalid_argument("native color readback resource");
            auto bytes=texture_store->ReadImage(r->Image(image_slot),s->desc.Width,s->desc.Height,native_surfaces::PixelBytes(s->desc.Format),r->level);
            if(r->display && s->desc.Format!=23)for(std::size_t i=0;i<bytes.size();i+=4)std::swap(bytes[i],bytes[i+2]);return bytes;
        };
        surface_session->write=[this](const std::shared_ptr<native_surfaces::Surface>& s,std::span<const std::byte> bytes){
            FlushRecording(BatchWaitCause::Writeback);auto r=std::dynamic_pointer_cast<SurfaceResource>(s->resource);if(!r || r->depth)throw std::invalid_argument("native color writeback resource");
            if(r->texture && !(r->texture->usage&1u)){auto next=*r->texture;auto& level=next.levels.at(r->level);level.bytes.assign(bytes.begin(),bytes.end());for(unsigned i=0;i<next.levels.size();++i){if(i!=r->level && next.levels[i].locked)throw std::logic_error("other mip level locked during surface upload");}next.SetLevelLocked(r->level,false);auto image=texture_store->Upload(next);r->texture->levels.at(r->level).bytes.swap(level.bytes);r->texture->image=std::move(image);r->texture->dirty=false;return;}
            if(r->display && s->desc.Format!=23){auto converted=std::vector<std::byte>(bytes.begin(),bytes.end());for(std::size_t i=0;i<converted.size();i+=4)std::swap(converted[i],converted[i+2]);texture_store->WriteImage(r->Image(image_slot),s->desc.Width,s->desc.Height,4,converted);}
            else texture_store->WriteImage(r->Image(image_slot),s->desc.Width,s->desc.Height,native_surfaces::PixelBytes(s->desc.Format),bytes,r->level);
        };
    }
    Impl(SwitchWindow& window,std::uint32_t texture_bytes):window(window),extent(window.ReadClientRect()),baseline_extent(extent),baseline_interval(window.NativeWindow().swap_interval),baseline_crop(window.NativeWindow().crop){
#if defined(SRHD_PRODUCT_RENDERER) || defined(MATRIXGAME_INTEGRATED_OPTIMIZATION_PRESET)
        std::fprintf(stderr,"[MATRIX_OPT] mask=%llu\n",static_cast<unsigned long long>(OptimizationBits(optimization_mask)));
#endif
        // Do not adopt or disrupt a swapchain belonging to the main game.
        if(window.NativeWindow().slots_configured)throw std::logic_error("native window already has configured display buffers");
        diagnostic_sdk_warnings.store(0);
        struct Rollback {Impl& self;bool committed{};~Rollback(){if(!committed){try{if(self.queue)self.presentation_state.Release();}catch(...){std::fprintf(stderr,"native construction presentation rollback failed\n");}self.RestoreWindow();}}} rollback{*this};
        {diagnostic::Operation trace("A.deko.Device");
        device=dk::DeviceMaker{}.setCbDebug(DiagnosticSdkReport).setFlags(DkDeviceFlags_DepthZeroToOne|DkDeviceFlags_OriginUpperLeft).create();
        if(!device)throw std::runtime_error("deko device creation failed");}
        {diagnostic::Operation trace("A.deko.Queue");
        const auto maker=dk::QueueMaker{device}.setFlags(DkQueueFlags_Graphics);
        queue=maker.create();
        diagnostics.command_backing_limit=NativeCommandMemory<CommandDriver>::QuotaBytes;
        diagnostics.queue_command_bytes=maker.commandMemorySize;
        diagnostics.queue_flush_threshold=maker.flushThreshold;
        if(!queue)throw std::runtime_error("deko queue creation failed");}
        {diagnostic::Operation trace("A.material_shader_pair");
        programs=std::make_unique<materials::DekoCombinerProgram>(device,
            std::as_bytes(std::span{materials::compiled::frag}),std::as_bytes(std::span{materials::compiled::vert}));
        if(!programs->VertexReady())throw Unsupported("native material shader pair did not initialize");}
        {diagnostic::Operation trace("A.gamma_shader_pair");
        gamma_program=std::make_unique<DekoGammaProgram>(device,std::as_bytes(std::span{gamma_compiled::vert}),std::as_bytes(std::span{gamma_compiled::frag}));}
        state.Edit().vertex.Viewport({0,0,std::uint32_t(extent.right),std::uint32_t(extent.bottom),0,1});
        {diagnostic::Operation trace("A.command_backing");
        current->command_memory=Allocate(command_bytes);
        command_discard=Allocate(NativeCommandMemory<CommandDriver>::QuotaBytes);
        commands=dk::CmdBufMaker{device}.setUserData(this).setCbAddMem(RefillCommands).create();if(!commands)throw std::bad_alloc();}
        Presentation initial{};initial.BackBufferWidth=extent.right;initial.BackBufferHeight=extent.bottom;
        initial.BackBufferFormat=PixelFormat::Argb8;initial.hDeviceWindow=window.Identity();initial.Windowed=true;initial.SwapEffect=1;
        initial.EnableAutoDepthStencil=true;initial.AutoDepthStencilFormat=PixelFormat::Depth24Stencil8;initial.PresentationInterval=1;initial.Flags=2;
        // Keep enough scanout images for a later change to immediate presentation.
        initial.BackBufferCount=3;
        initial=presentation::Plan(initial,window.Identity(),0);
        CheckDeviceResult(presentation_state.Reset(initial),"native initial presentation");
        texture_store=std::make_unique<native_texture::DekoTextureStore>(device,queue,texture_bytes);
        texture_session=std::make_shared<native_texture::Session>();
        const auto transfer=[this](const native_texture::Texture& t,std::span<const std::byte> pixels,int pitch){
            try{
                auto direct_source=DK_GPU_ADDR_INVALID;
                if(campaign_compute && t.external_canvas_pixels && !pixels.empty()){
                    const auto& level=t.levels.front();
                    if(pixels.size()>=std::size_t(pitch)*level.height)
                        direct_source=campaign_compute->FrameSource(pixels.data(),level.width,level.height,pitch);
                }
                auto image=texture_store->Upload(t,pixels,pitch,direct_source);++diagnostics.session_uploads;return image;
            }
            catch(const native_texture::ResidencyExhausted&){
                if(SamplePressure(++diagnostics.texture_pressure_events)){
                diagnostic::Record("pressure","texture.arena_exhausted","managed residency may reclaim unpinned images",native_texture::OutOfVideoMemory);
                diagnostic::Metric("texture.arena_free",texture_store->Free());diagnostic::Metric("texture.arena_largest",texture_store->Available());
                diagnostic::Metric("texture.request_width",t.levels.front().width);diagnostic::Metric("texture.request_height",t.levels.front().height);
                diagnostic::Metric("texture.request_format",t.format);diagnostic::Metric("texture.managed_evictions",texture_session->managed_evictions);
                }
                throw;
            }
        };
        texture_session->upload=[transfer](const native_texture::Texture& t){return transfer(t,{},0);};
        texture_session->upload_canvas=transfer;
        SurfaceCallbacks();
        rollback.committed=true;
    }
    DeviceResult Reset(Presentation& request,std::uint32_t refresh=0)noexcept{
        Presentation planned;
        try{
            planned=request;
            if(!planned.BackBufferCount && presentation_state.Active())
                planned.BackBufferCount=Targets().value.BackBufferCount;
            planned=presentation::Plan(planned,window.Identity(),refresh);
        }
        catch(const std::invalid_argument&){return presentation::InvalidCall;}
        catch(...){return presentation::NotAvailable;}
        const auto result=presentation_state.Reset(planned);if(result==DeviceSuccess)request=planned;return result;
    }
    void RestoreWindow()noexcept{
        const auto size=nwindowSetDimensions(&window.NativeWindow(),baseline_extent.right,baseline_extent.bottom);
        const auto interval=nwindowSetSwapInterval(&window.NativeWindow(),baseline_interval);
        const auto crop=nwindowSetCrop(&window.NativeWindow(),baseline_crop.left,baseline_crop.top,baseline_crop.right,baseline_crop.bottom);
        if(size || interval || crop)std::fprintf(stderr,"native window baseline restore failed: %08x/%08x/%08x\n",unsigned(size),unsigned(interval),unsigned(crop));
    }
    materials::VertexUpload VertexPayload(std::span<const materials::Vertex> vertices,const materials::FixedVertexState& vertex)const noexcept{
        if(!(optimization_mask&PackVertices) || vertices.size()<8 || vertices.size()>4096)
            return {vertices};
        const auto fvf=vertex.Layout();
        const bool packable=(optimization_mask&PreparedVertexPacking)?vertex.PackableLayout():materials::CanPackVertex(fvf);
        if(!packable)return {vertices};
        const auto count=(optimization_mask&CompactUvLayout)?(fvf>>8)&15:8;
        return {vertices,materials::PackedVertexBytes(count),bool(optimization_mask&FixedUvVertexUpload)};
    }
    void UploadVertices(const materials::VertexUpload& upload,std::byte* destination)noexcept{
        upload.Write(destination);
        diagnostics.packed_vertex_bytes_saved+=upload.vertices.size_bytes()-upload.Bytes();
        if(upload.packed_stride && upload.UvCount()<8)++diagnostics.short_vertex_uploads;
    }
    bool Record(std::span<const materials::Vertex> vertices,std::span<const std::byte> indices,
                DkIdxFormat index_format,std::uint32_t count,std::int32_t base,DkPrimitive primitive,
                const NativeRenderState* override_state=nullptr,const NativeGeometryCache::Key* geometry_key=nullptr,
                const NativeGeometryCache::Binding* reused_geometry=nullptr,bool persistent_geometry=false){
        if(vertices.empty())return RecordUpload({},indices,index_format,count,base,primitive,override_state,geometry_key,
            reused_geometry,persistent_geometry);
        const auto& vertex=(override_state?*override_state:state.Read()).vertex;
        return RecordUpload(VertexPayload(vertices,vertex),indices,index_format,count,base,primitive,override_state,geometry_key,
            reused_geometry,persistent_geometry);
    }
    bool RecordUpload(materials::VertexUpload vertices,std::span<const std::byte> indices,
                DkIdxFormat index_format,std::uint32_t count,std::int32_t base,DkPrimitive primitive,
                const NativeRenderState* override_state,const NativeGeometryCache::Key* geometry_key,
                const NativeGeometryCache::Binding* reused_geometry,bool persistent_geometry){
        ProfileScope timing(diagnostics.draw_cpu);
        if(!frame)throw Unsupported("original draw requires a live native acquire/frame scope");
        const auto& saved_state=override_state?*override_state:state.Read();
        frame.RequireDraw(override_state!=nullptr);
        const auto target=presenting?surface_session->primary_color:surface_session->color;
        if(!target)throw std::logic_error("native draw has no color attachment");
        PreparedDrawState prepared;
        {ProfileScope validation_timing(diagnostics.state_validation);
        const bool optimize=optimization_mask&ReusePreparedState;
        const bool cached_rules=optimization_mask&CachedDrawValidation;
        prepared=saved_state.PrepareDraw(primitive==DkPrimitive_Points,primitive==DkPrimitive_Lines || primitive==DkPrimitive_LineStrip,
            target->desc.MultiSampleType,target->desc.MultiSampleQuality,optimize,cached_rules,optimization_mask&CachedSamplerValidation,
            optimization_mask&PreparedFillMode,optimization_mask&ReusePreparedFog);
        if(optimize && cached_rules && saved_state.registers.Canonical())++diagnostics.cached_draw_rule_checks;}
        const auto& stencil=prepared.stencil;const auto stencil_depth=presenting?surface_session->primary_depth:surface_session->depth;
        RequireStencilAttachment(stencil,bool(stencil_depth),stencil_depth?stencil_depth->desc.Format:0);
        const auto& vertex=saved_state.vertex;
        const auto& textures=saved_state.textures;const auto& samplers=saved_state.samplers;
        const bool alpha_target=target->desc.Format==28;
        const auto raster=alpha_target?AlphaTargetRaster(saved_state.raster):saved_state.raster;const auto cull=saved_state.cull;
        auto uniforms=vertex.Prepare(optimization_mask&CacheVertexProcessing,optimization_mask&ReusePreparedLights);const auto& fog=prepared.fog;
        const auto packed_stride=reused_geometry?reused_geometry->packed_stride:vertices.packed_stride;
        const auto uv_count=materials::VertexUpload{{},packed_stride}.UvCount();
        if(uv_count<8)uniforms.coordinates[2][3]=uv_count+1;
        const bool specialize_material=optimization_mask&SpecializeMaterial;
        if(specialize_material){
            const auto fast=materials::SelectSingleTexturePath(prepared.combiner);
            unsigned extended=0;
            if(optimization_mask&TrimTextureStages){
                if(!fast)extended=materials::SelectExtendedTexturePath(prepared.combiner);
                if(uniforms.controls[0] && !(uniforms.controls[3]&4))
                    uniforms.coordinates[1][3]=materials::ActiveLightLimit(uniforms);
            }
            prepared.combiner.stages[0].alpha[3]|=fast|extended;
            uniforms.coordinates[0][3]=materials::NeededVertexWork(prepared.combiner,uniforms);
            if(fast)++diagnostics.single_texture_draws;
            if(extended)++diagnostics.extended_material_draws;
        }
        static_assert(NativeDrawUpload::UniformBytes==materials::uniform_packet::Bytes);
        static_assert(NativeDrawUpload::ArenaUniformBytes==materials::uniform_packet::MinimumBytes);
        static_assert(NativeDrawUpload::ArenaVertexUniformBytes==materials::uniform_packet::VertexBytes);
        std::optional<materials::uniform_packet::Fragment> fragment;
        if(optimization_mask&ReuseFragmentBindings)fragment.emplace(prepared.combiner,fog,saved_state.shade,alpha_target);
        const bool uniform_history=optimization_mask&UniformHistory;
        const bool descriptor_history=optimization_mask&DescriptorHistory;
        const bool extended_image_history=optimization_mask&ExtendedImageHistory;
        const auto uniform_generation=fragment_uniforms.Generation();
        const auto fragment_hit=fragment?fragment_uniforms.Find(*fragment,uniform_history):std::nullopt;
        bool fragment_reused=fragment_hit.has_value();
        const bool compact_uniforms=optimization_mask&CompactUniforms;
        const bool compact_uploads=optimization_mask&CompactDrawUploads;
        const auto vertex_hit=(compact_uniforms && (fragment_reused || (compact_uploads && fragment)))
            ?vertex_uniforms.Find(uniforms,uniform_history):std::nullopt;
        bool vertex_reused=vertex_hit.has_value();
        DrawPacket packet;
        bool any_texture=false;
        const auto sampled_slots=uniforms.coordinates[0][3]&255u;
        const bool compact_images=compact_uploads && specialize_material && (optimization_mask&CompactImageDescriptors);
        const unsigned image_slots=compact_images?std::max(1u,unsigned(std::bit_width(sampled_slots))):NativeDrawUpload::Slots;
        const auto collect_images=[&]{
            for(unsigned i=0;i<8;++i)if(textures[i]){
                if(target->texture==textures[i])throw Unsupported("render target texture feedback is invalid");
                if(specialize_material && !(uniforms.coordinates[0][3]&(1u<<i))){
                    ++diagnostics.unsampled_textures_omitted;
                    continue;
                }
                packet.images[i]=native_texture::Resident(textures[i],optimization_mask&TextureLockSummary);
                any_texture=true;
            }
        };
        std::uint64_t image_address{};
        bool image_reused=false;
        const bool cache_empty_images=compact_uploads && (optimization_mask&EmptyImageSet);
        if(compact_uploads){
            ProfileScope timing(diagnostics.residency);
            collect_images();
            if(cache_empty_images && !any_texture){
                if(const auto empty=image_set_cache.FindEmpty(image_slots)){image_address=*empty;image_reused=true;}
            }else image_reused=image_set_cache.Find(packet.images,image_address,descriptor_history,extended_image_history,image_slots);
        }
        const bool sampled_sampler_keys=specialize_material && (optimization_mask&SampledSamplerKeys);
        NativeSamplerSetCache::Key sampler_key;
        if(sampled_sampler_keys){
            // Only slots selected by NeededVertexWork are sampled. Cached
            // sets still describe every slot for subsequent draws.
            sampler_key=NativeSamplerSetCache::MakeSampledKey(samplers,sampled_slots);
            diagnostics.sampler_key_slots_omitted+=8-std::popcount(sampled_slots);
        }else for(unsigned i=0;i<8;++i)sampler_key[i]=samplers[i].Words();
        std::uint64_t sampler_address{};
        bool sampler_reused=sampled_sampler_keys
            ?sampler_set_cache.FindSampled(sampler_key,sampled_slots,sampler_address,descriptor_history)
            :sampler_set_cache.Find(sampler_key,sampler_address,descriptor_history);
        const auto plan_upload=[&]{
            return NativeDrawUpload::PrepareArena(vertices.Bytes(),indices.size(),
                !(vertex_reused && fragment_reused),!sampler_reused,fragment_reused && !vertex_reused,
                bool(reused_geometry),!image_reused,vertex_reused && !fragment_reused,optimization_mask&PackedUploadSections,image_slots);
        };
        auto upload_plan=plan_upload();
        auto limits=batch.LimitsReached(upload_plan.layout().bytes);
        // Offscreen minimap construction can retain thousands of SDK upload objects.
        if(image_slot<0 && batch.Draws()>=NativeDrawBatch::DrawLimit)limits|=NativeDrawBatch::DrawCount;
        if(upload_plan.layout().bytes && current->upload_arena.HasBlock() && !current->upload_arena.Fits(upload_plan.layout().bytes)){
            if(!reused_geometry)++diagnostics.upload_arena_fills;
            limits|=NativeDrawBatch::UploadBytes;
        }
        // Start the GPU sooner on typical two-list battles. Keep the physical
        // arena and the subsequent list limits unchanged.
        const bool early_ready=(optimization_mask&AdaptiveEarlySubmission)?early_submission.Ready(batch.Draws()):
            ((optimization_mask&SplitAtUploadThreshold) && batch.Bytes()>=6ull*1024*1024);
        const bool can_split=!limits && !presenting && !override_state && (optimization_mask&DrawLimitSdkFlush) && draw_drain_sdk_flush &&
            image_slot>=0 &&
            !command_pages.Pages() && !command_pages.NeedsDrain();
        const bool opportunistic=optimization_mask&OpportunisticSubmission;
        const bool early=!opportunistic && can_split && early_ready && first_draw_batch &&
            current->upload_arena.Capacity()<=NativeArenaLargeBytes;
        if(early)limits|=NativeDrawBatch::UploadBytes;
        const auto cause=BatchLimitCause(limits,command_pages.NeedsDrain());
        bool split=false;
        if(opportunistic && can_split && (!reused_geometry || persistent_geometry) &&
           early_submission.Opportunistic(batch.Draws(),visible_frame_draws,deferred.Pending())){
            early_submission.Attempt();
            if(TryDeferBatch(BatchLimitCause(NativeDrawBatch::UploadBytes,false),true)){
                if(deferred.Pending()){
                    ++diagnostics.early_submissions;
                    if(!first_draw_batch)++diagnostics.early_after_drain;
                }
                first_draw_batch=false;
                ++diagnostics.batch_drains;
                split=true;
            }
        }
        if(unsigned(cause)){
            // Rebuild from CPU buffers after rollover; the old arena may be
            // submitted or recycled by the time the new commands execute.
            if(reused_geometry && !persistent_geometry)return false;
            DrainBatch(cause);
            if(early)++diagnostics.early_submissions;
            split=true;
        }
        if(split){
            sampler_reused=fragment_reused=vertex_reused=image_reused=false;
            upload_plan=plan_upload();
        }
        BindTargets(presenting);
        if(reused_geometry && !persistent_geometry){
            const auto* still_cached=(optimization_mask&ReuseGeometryCacheSlot)
                ?indexed_geometry->FindAt(*geometry_key,reused_geometry->cache_slot):indexed_geometry->Find(*geometry_key);
            if(!still_cached)return false;
        }
        // A recorder boundary must never leave a borrowed address behind. If
        // a future BindTargets path retires the batch, replan with storage.
        if((sampler_reused || fragment_reused || vertex_reused || image_reused) &&
           fragment_uniforms.Generation()!=uniform_generation){
            if(reused_geometry && !persistent_geometry)return false;
            sampler_reused=fragment_reused=vertex_reused=image_reused=false;
            upload_plan=plan_upload();
            auto retry_limits=batch.LimitsReached(upload_plan.layout().bytes);
            if(image_slot<0 && batch.Draws()>=NativeDrawBatch::DrawLimit)retry_limits|=NativeDrawBatch::DrawCount;
            if(upload_plan.layout().bytes && current->upload_arena.HasBlock() && !current->upload_arena.Fits(upload_plan.layout().bytes)){retry_limits|=NativeDrawBatch::UploadBytes;++diagnostics.upload_arena_fills;}
            const auto retry=BatchLimitCause(retry_limits,command_pages.NeedsDrain());
            if(unsigned(retry)){DrainBatch(retry);BindTargets(presenting);}
        }
        if(upload_plan.layout().bytes && !current->upload_arena.HasBlock()){
            auto ensure=[&]{
                return current->upload_arena.Ensure(upload_plan.layout().bytes,frame_budget,[this](std::uint64_t requested){
                    const auto plan=PlanUploadReuse(completed_blocks,requested,frame_budget);
                    return DrawMemory(requested,plan.capacity);
                },arena_preference.Preferred((optimization_mask&ReuseDrawArena) && !first_draw_batch));
            };
            bool fallback;
            try{fallback=ensure();}
            catch(const std::bad_alloc&){
                if(!deferred.Pending())throw;
                WaitDeferred();
                fallback=ensure();
            }
            arena_preference.CompletedAllocation(fallback);
            if(fallback)++diagnostics.upload_arena_fallbacks;
        }
        if(upload_plan.layout().bytes){
            const auto slice=current->upload_arena.Append(upload_plan.layout().bytes,NativeDrawUpload::ArenaSliceAlignment);
            packet.upload=NativeDrawUpload{slice.cpu,slice.gpu,std::uint32_t(slice.bytes),vertices.Bytes(),
                indices,upload_plan,false,[&](std::byte* destination){UploadVertices(vertices,destination);}};
        }else ++diagnostics.upload_free_draws;
        {
        ProfileScope residency_timing(diagnostics.residency);
        std::array<const DkImageDescriptor*,8> image_descriptors{};
        if(!compact_uploads)collect_images();
        const auto descriptor_for=[&](unsigned i){
            bool reused=false;
            const auto& descriptor=image_descriptor_cache.Get(i,packet.images[i],[](const auto& value){
                auto image=std::dynamic_pointer_cast<native_texture::DekoTextureStore::ResidentImage>(value);
                if(!image)throw std::logic_error("native texture image belongs to another backend");
                return image->descriptor;
            },reused);
            if(reused)++diagnostics.image_descriptor_reuses;
            return &descriptor;
        };
        if(!(optimization_mask&ReuseDrawArena))
            for(unsigned i=0;i<8;++i)if(packet.images[i])image_descriptors[i]=descriptor_for(i);
        if(image_reused || (!compact_uploads && image_set_cache.Find(packet.images,image_address,descriptor_history,extended_image_history))){
            ++diagnostics.image_set_reuses;
            if(image_reused)++diagnostics.image_slices_omitted;
        }
        else if(cache_empty_images && !any_texture){
            packet.upload.ClearImages();
            image_address=packet.upload.Images();
            image_set_cache.PublishEmpty(image_address,image_slots);
        }
        else{
            if(!any_texture)packet.upload.ClearImages();
            const DkImageDescriptor empty_descriptor{};
            for(unsigned i=0;i<image_slots;++i)if(packet.images[i]){
                if(!image_descriptors[i])image_descriptors[i]=descriptor_for(i);
                packet.upload.WriteImage(i,*image_descriptors[i]);
            }else if(any_texture)packet.upload.WriteImage(i,empty_descriptor);
            // A cache hit borrows descriptors and image owners from this same
            // list. Only the first publication needs to retain another set.
            current->draw_images.push_back(std::move(packet.images));
            image_address=packet.upload.Images();
            image_set_cache.Publish(current->draw_images.back(),image_address,descriptor_history,extended_image_history,image_slots);
        }
        packet.image_address=image_address;
        }
        ProfileScope encode_timing(diagnostics.command_encode);
        if(sampler_reused && fragment_uniforms.Generation()!=uniform_generation)
            throw std::logic_error("sampler set retired during draw preparation");
        if(sampler_reused){++diagnostics.sampler_set_reuses;++diagnostics.sampler_slices_omitted;}
        else{
            for(unsigned i=0;i<8;++i){bool reused=false;
                if(sampled_sampler_keys && !(sampled_slots&(1u<<i)))sampler_key[i]=samplers[i].Words();
                const auto& descriptor=sampler_cache.Get(i,sampler_key[i],[&]{
                    const auto sampler=MakeDekoSampler(samplers[i]);dk::SamplerDescriptor value;value.initialize(sampler);return value;
                },reused);
                if(reused)++diagnostics.sampler_descriptor_reuses;
                packet.upload.WriteSampler(i,descriptor);
            }
            sampler_address=packet.upload.Samplers();sampler_set_cache.Publish(sampler_key,sampler_address,descriptor_history);
        }
        packet.sampler_address=sampler_address;
        static const std::array<DkResHandle,8> handles=[](){std::array<DkResHandle,8> value{};for(unsigned i=0;i<8;++i)value[i]=dkMakeTextureHandle(i,i);return value;}();
        if(vertex_reused && fragment_reused){
            packet.material={*vertex_hit,true,handles,*fragment_hit};
            ++diagnostics.uniform_slices_omitted;
        }else if(vertex_reused){
            materials::uniform_packet::WriteFragment(packet.upload.UniformStorage(),*fragment);
            const auto address=packet.upload.UniformAddress();
            fragment_uniforms.Publish(*fragment,address,uniform_history);
            packet.material={*vertex_hit,true,handles,address};
            ++diagnostics.fragment_only_uploads;
        }else if(fragment_reused){
            packet.material=programs->PrepareVertexSlice(handles,uniforms,packet.upload.UniformStorage(),packet.upload.UniformAddress(),*fragment_hit);
            ++diagnostics.fragment_uniform_reuses;
        }else{
            auto storage=packet.upload.UniformStorage();
            const auto address=packet.upload.UniformAddress();
            if(fragment)packet.material=programs->PrepareUniformSlice(*fragment,handles,&uniforms,storage,address);
            else packet.material=programs->PrepareUniformSlice(prepared.combiner,handles,&uniforms,alpha_target,&fog,
                saved_state.shade,storage,address);
            if(fragment)fragment_uniforms.Publish(*fragment,packet.material.FragmentAddress(),uniform_history);
        }
        if(compact_uniforms && !vertex_reused){
            vertex_uniforms.Publish(uniforms,packet.material.VertexAddress(),uniform_history);
        }
        if(packet.upload.StorageBytes()!=upload_plan.layout().bytes)throw std::logic_error("native arena upload capacity changed before publication");
        auto& saved=packet;batch.Add(upload_plan.layout().bytes);++diagnostics.recorded_draws;
        if(image_slot>=0)++visible_frame_draws;
        const auto uniform_bytes=(vertex_reused && fragment_reused)?0:saved.upload.UniformStorage().size();
        diagnostics.upload_requested_bytes+=upload_plan.layout().bytes-uniform_bytes;
        diagnostics.upload_reserved_bytes+=saved.upload.StorageBytes()-uniform_bytes;
        diagnostics.arena_slice_bytes+=saved.upload.StorageBytes();
        diagnostics.max_live_draw_packets=std::max(diagnostics.max_live_draw_packets,batch.Draws());
        diagnostics.max_live_draw_bytes=std::max(diagnostics.max_live_draw_bytes,batch.Bytes());
        const bool prepared_viewport=optimization_mask&PreparedRasterViewport;
        const auto raster_viewport=prepared_viewport?vertex.RasterViewport():LegacyRasterViewport(uniforms.viewport);
        if(draw_command_state.NeedsViewport(raster_viewport)){
            commands.setViewports(0,{{raster_viewport[0],raster_viewport[1],raster_viewport[2],raster_viewport[3],0,1}});
            draw_command_state.ViewportBound(raster_viewport);
        }else ++diagnostics.viewport_reuses;
        const auto clip=prepared_viewport?vertex.RasterScissor():LegacyRasterClip(uniforms.viewport);
        if(draw_command_state.NeedsScissor(clip)){
            commands.setScissors(0,{{clip[0],clip[1],clip[2],clip[3]}});draw_command_state.ScissorBound(clip);
        }else ++diagnostics.scissor_reuses;
        const auto fill_mode=prepared.fill_mode?prepared.fill_mode:saved_state.Render(8);
        const std::array<std::uint32_t,2> raster_key{std::uint32_t(cull),fill_mode};
        if(draw_command_state.NeedsRaster(raster_key)){
            dk::RasterizerState rs;rs.setFrontFace(DkFrontFace_CW).setProvokingVertex(DkProvokingVertex_First).setCullMode(cull==1?DkFace_None:cull==2?DkFace_Front:DkFace_Back);
            ApplyLegacyPolygonMode(rs,fill_mode);commands.bindRasterizerState(rs);draw_command_state.RasterBound(raster_key);
        }else ++diagnostics.raster_reuses;
        if(primitive==DkPrimitive_Lines || primitive==DkPrimitive_LineStrip || fill_mode==2){
            // Rebind after any recording boundary or foreign renderer.
            if(draw_command_state.NeedsLineState()){
                commands.setLineWidth(1.f);commands.setLineStipple(false,1,0xffff);draw_command_state.LineStateBound();
            }else ++diagnostics.line_reuses;
        }
        const bool split_stencil=optimization_mask&SplitStencilCommands;
        const NativeCommandStateCache::DepthKey depth_key{raster.depth_test,raster.depth_write,
            std::uint32_t(raster.depth_compare),split_stencil?stencil.PipelineState():stencil};
        const bool bind_depth=draw_command_state.NeedsDepth(depth_key);
        dk::DepthStencilState depth;
        const auto stencil_masks=stencil.DynamicKey();
        if(bind_depth){
            depth.setDepthTestEnable(raster.depth_test).setDepthWriteEnable(raster.depth_write).setDepthCompareOp(static_cast<DkCompareOp>(raster.depth_compare));
            PrepareStencil(commands,depth,depth_key.stencil,!split_stencil);
            if(!split_stencil)draw_command_state.StencilMasksBound(stencil_masks);
        }
        if(stencil.enabled && draw_command_state.NeedsStencilMasks(stencil_masks)){
            SetStencilMasks(commands,stencil);
            draw_command_state.StencilMasksBound(stencil_masks);
        }
        if(draw_command_state.NeedsMultisample()){commands.bindMultisampleState(dk::MultisampleState{});draw_command_state.MultisampleBound();}
        else ++diagnostics.multisample_reuses;
        const auto color_key=raster.Words();
        using ColorCache=NativeCommandStateCache;
        const auto color_changes=(optimization_mask&SplitColorCommands)?draw_command_state.ColorChanges(color_key):
            (draw_command_state.NeedsColor(color_key)?ColorCache::AllColorCommands:0u);
        if(color_changes&ColorCache::ColorState){
            dk::ColorState color;color.setBlendEnable(0,raster.blend_enable).setAlphaCompareOp(raster.alpha_test?static_cast<DkCompareOp>(raster.alpha_compare):DkCompareOp_Always);
            commands.bindColorState(color);
        }
        if(color_changes&ColorCache::ColorWrite){
            dk::ColorWriteState write;write.setMask(0,raster.color_write);commands.bindColorWriteState(write);
        }
        if(bind_depth){commands.bindDepthStencilState(depth);draw_command_state.DepthBound(depth_key);}else ++diagnostics.depth_reuses;
        if(color_changes&ColorCache::BlendState){
            dk::BlendState blend;blend.setFactors(static_cast<DkBlendFactor>(raster.source),static_cast<DkBlendFactor>(raster.destination),static_cast<DkBlendFactor>(raster.source),static_cast<DkBlendFactor>(raster.destination))
                .setOps(static_cast<DkBlendOp>(raster.operation),static_cast<DkBlendOp>(raster.operation));
            commands.bindBlendStates(0,{blend});
        }
        if(color_changes&ColorCache::AlphaRef)commands.setAlphaRef(float(raster.alpha_reference)/255);
        if(color_changes)draw_command_state.ColorBound(color_key);
        else ++diagnostics.color_reuses;
        if(optimization_mask&SplitColorCommands)diagnostics.color_commands_omitted+=4-std::popcount(color_changes);
        const bool bind_layout=draw_command_state.NeedsVertexLayout(packed_stride);
        if(bind_layout){
            std::array<DkVtxAttribState,12> attributes;
            for(unsigned i=0;i<12;++i){
                const bool compact_uv=packed_stride && i>=4;
                // Omitted inputs are synthesized in the shader. Bind a valid
                // in-record offset so no attribute can address outside the stride.
                const auto offset=compact_uv?(i-4<uv_count?64+(i-4)*8:0):i*16;
                attributes[i]={0,0,offset,
                    compact_uv?DkVtxAttribSize_2x32:DkVtxAttribSize_4x32,DkVtxAttribType_Float,0};
            }
            commands.bindVtxAttribState(attributes);
            commands.bindVtxBufferState({{packed_stride?packed_stride:std::uint32_t(sizeof(materials::Vertex)),0}});
            draw_command_state.VertexLayoutBound(packed_stride);
        }else ++diagnostics.vertex_layout_reuses;
        const auto vertex_address=reused_geometry?reused_geometry->vertices:saved.upload.Vertices();
        const auto vertex_bytes=reused_geometry?reused_geometry->vertex_bytes:vertices.Bytes();
        const bool bind_vertex_buffer=!compact_uniforms || draw_command_state.NeedsVertexBuffer(vertex_address,vertex_bytes);
        if(bind_vertex_buffer){
            commands.bindVtxBuffer(0,vertex_address,vertex_bytes);
            draw_command_state.VertexBufferBound(vertex_address,vertex_bytes);
        }else ++diagnostics.geometry_bind_reuses;
        const bool bind_images=draw_command_state.NeedsImageSet(saved.image_address,image_slots);
        if(bind_images){
            commands.bindImageDescriptorSet(saved.image_address,image_slots);draw_command_state.ImageSetBound(saved.image_address,image_slots);
        }else ++diagnostics.image_bind_reuses;
        const bool bind_samplers=draw_command_state.NeedsSamplerSet(saved.sampler_address);
        if(bind_samplers){
            commands.bindSamplerDescriptorSet(saved.sampler_address,8);draw_command_state.SamplerSetBound(saved.sampler_address);
        }else ++diagnostics.sampler_bind_reuses;
        const bool bind_material=draw_command_state.NeedsMaterialBindings();
        const auto fragment_gpu=saved.material.FragmentAddress();
        const bool bind_fragment=!(optimization_mask&ReuseFragmentBindings) || draw_command_state.NeedsFragmentUniforms(fragment_gpu);
        const auto vertex_gpu=saved.material.VertexAddress();
        const bool bind_vertex=!compact_uniforms || draw_command_state.NeedsVertexUniforms(vertex_gpu);
        programs->Bind(commands,saved.material,bind_material,bind_fragment,bind_vertex);
        draw_command_state.VertexUniformsBound(vertex_gpu);
        draw_command_state.FragmentUniformsBound(fragment_gpu);
        if(bind_material)draw_command_state.MaterialBindingsBound();else ++diagnostics.material_binding_reuses;
        const bool invalidate_l2=draw_visibility.InvalidateL2(optimization_mask&InvalidateOnlyDirtyUploads);
        if(invalidate_l2)++diagnostics.draw_l2_invalidations;
        const bool indexed=(reused_geometry && reused_geometry->indices) || !indices.empty();
        const auto index_address=indexed?(reused_geometry?reused_geometry->indices:saved.upload.Indices()):0;
        const bool bind_indices=indexed && (!compact_uniforms || draw_command_state.NeedsIndexBuffer(index_address,index_format));
        const bool selective_barriers=optimization_mask&SelectVisibilityBarriers;
        const bool shader_dirty=bind_material || bind_fragment || bind_vertex || bind_layout || bind_vertex_buffer || bind_indices;
        const bool descriptors_dirty=bind_images || bind_samplers;
        unsigned invalidate=invalidate_l2?DkInvalidateFlags_L2Cache:0u;
        if(!selective_barriers || invalidate_l2 || shader_dirty || descriptors_dirty)invalidate|=DkInvalidateFlags_Shader;
        else ++diagnostics.shader_invalidations_omitted;
        if(!selective_barriers || invalidate_l2 || descriptors_dirty)invalidate|=DkInvalidateFlags_Descriptors;
        else ++diagnostics.descriptor_invalidations_omitted;
        if(invalidate)commands.barrier(DkBarrier_None,invalidate);
        if(indexed){
            if(bind_indices){
                commands.bindIdxBuffer(index_format,index_address);
                draw_command_state.IndexBufferBound(index_address,index_format);
            }else ++diagnostics.geometry_bind_reuses;
            commands.drawIndexed(primitive,count,1,0,base,0);
        }else commands.draw(primitive,count,1,0,0);
        command_pages.Check();
        if(indexed && geometry_key && !reused_geometry)
            indexed_geometry->Publish(*geometry_key,{vertex_address,index_address,vertex_bytes,packed_stride});
        if(persistent_geometry){
            ++diagnostics.resident_geometry_draws;
            if(reused_geometry && reused_geometry->small_resident)++diagnostics.small_resident_draws;
        }
        else if(reused_geometry)++diagnostics.geometry_reuses;
        return true;
    }
    auto* ResidentGeometry()noexcept{
        if(!(optimization_mask&KeepResidentGeometry))return static_cast<NativeResidentGeometry<dk::UniqueMemBlock>*>(nullptr);
        if(!tried_resident_geometry){
            tried_resident_geometry=true;
            resident_geometry.reset(new(std::nothrow) NativeResidentGeometry<dk::UniqueMemBlock>(
                optimization_mask&AssociativeGeometry,optimization_mask&RepeatedSmallResidentMeshes));
        }
        return resident_geometry.get();
    }
    std::optional<NativeGeometryCache::Binding> FindResident(const NativeGeometryCache::Key& key){
        return FindResidentAt(key,NativeGeometryCache::Index(key));
    }
    std::optional<NativeGeometryCache::Binding> FindResidentAt(const NativeGeometryCache::Key& key,std::size_t slot){
        auto* cache=ResidentGeometry();
        const auto* binding=cache?cache->FindAt(key,slot):nullptr;
        if(!binding)return {};
        ++diagnostics.resident_geometry_hits;
        if(binding->small_resident)++diagnostics.small_resident_hits;
        return *binding;
    }
    void RecordStatic(const NativeGeometryCache::Key* key,std::span<const materials::Vertex> vertices,
        std::span<const std::byte> indices,DkIdxFormat format,std::uint32_t elements,int base,DkPrimitive primitive,
        bool allow_transient){
        const auto upload=VertexPayload(vertices,state.Read().vertex);
        if(key){
            if(auto* cache=ResidentGeometry()){
                const auto* binding=cache->UploadWritten(*key,upload.Bytes(),indices,[this](std::uint64_t size){
                    return Allocate(size,BlockKind::Draw);
                },upload.packed_stride,[&](std::byte* destination){UploadVertices(upload,destination);},
                    optimization_mask&CompactResidentGeometry);
                if(binding){
                    const auto stable=*binding;
                    RecordUpload({},{},format,elements,base,primitive,nullptr,nullptr,&stable,true);
                    return;
                }
            }
        }
        RecordUpload(upload,indices,format,elements,base,primitive,nullptr,allow_transient?key:nullptr,nullptr,false);
    }
    std::optional<profile_clock::Timestamp> DrawCursor(){
        auto& cursors=window.CursorStore();const auto icon=cursors.Visible();
        if(!icon || !window.Drawable()){cursor_icon.reset();cursor_texture.reset();return {};}
        if(icon!=cursor_icon){
            auto texture=std::make_shared<native_texture::Texture>();texture->session=texture_session;texture->format=21;texture->pool=1;
            native_texture::Level level{icon->width,icon->height,icon->width*4,icon->height,native_cursor::Bgra(*icon)};
            texture->levels.push_back(std::move(level));(void)native_texture::Resident(texture);
            texture_session->textures.push_back(texture);cursor_texture=std::move(texture);cursor_icon=icon;
        }
        NativeRenderState overlay;overlay.vertex.Layout(0x104);overlay.vertex.Viewport({0,0,unsigned(extent.right),unsigned(extent.bottom),0,1});
        overlay.vertex.Render(137,0);overlay.cull=1;overlay.raster.depth_test=overlay.raster.depth_write=false;overlay.raster.blend_enable=true;
        overlay.textures[0]=cursor_texture;overlay.combiner.Bind(0,true);overlay.combiner.Set(0,1,2);overlay.combiner.Set(0,2,2);overlay.combiner.Set(0,4,2);overlay.combiner.Set(0,5,2);overlay.combiner.Set(1,1,1);
        overlay.samplers[0].u=overlay.samplers[0].v=TextureAddress::Clamp;
        overlay.samplers[0].min=overlay.samplers[0].mag=TextureFilter::Point;overlay.samplers[0].mip=TextureMipFilter::None;
        auto position=cursors.Read();
        std::optional<profile_clock::Timestamp> aim_sample;
        if(window.SampleRobotAimForDisplay(position.x,position.y))aim_sample=profile_clock::Now();
        const auto quad=native_cursor::Quad(*icon,position);
        std::array<materials::Vertex,4> vertices;
        for(unsigned i=0;i<4;++i){vertices[i].position={quad[i].x,quad[i].y,0,1};vertices[i].uv[0]={quad[i].u,quad[i].v,0,1};}
        Record(vertices,{},DkIdxFormat_Uint16,4,0,DkPrimitive_TriangleStrip,&overlay);
        return aim_sample;
    }
    std::shared_ptr<debug_font::native::Session> Fonts(){
        if(font_session)return font_session;
        auto session=std::make_shared<debug_font::native::Session>();session->data=debug_font::native::Data::Load(debug_font::native::OriginalAsset());
        session->upload=[this](const debug_font::native::Data& source){
            auto atlas=std::make_shared<FontAtlas>();auto texture=std::make_shared<native_texture::Texture>();
            texture->session=texture_session;texture->format=21;texture->pool=1;
            texture->levels.push_back({source.width,source.height,source.width*4,source.height,source.rgba});
            (void)native_texture::Resident(texture);texture_session->textures.push_back(texture);atlas->texture=std::move(texture);return atlas;
        };
        session->draw=[this](const std::shared_ptr<debug_font::native::Atlas>& value,std::span<const debug_font::native::Quad> quads){
            auto atlas=std::dynamic_pointer_cast<FontAtlas>(value);if(!atlas)throw std::invalid_argument("debug atlas belongs to another backend");
            if(quads.size()>65536)throw std::length_error("debug font glyph draw budget");
            NativeRenderState overlay;overlay.vertex.Layout(0x144);overlay.vertex.Viewport({0,0,unsigned(extent.right),unsigned(extent.bottom),0,1});
            overlay.vertex.Render(137,0);overlay.cull=1;overlay.raster.depth_test=overlay.raster.depth_write=false;overlay.raster.blend_enable=true;
            overlay.textures[0]=atlas->texture;overlay.combiner.Bind(0,true);
            for(unsigned op:{1u,4u})overlay.combiner.Set(0,op,4);
            for(unsigned argument:{2u,5u})overlay.combiner.Set(0,argument,2);
            for(unsigned argument:{3u,6u})overlay.combiner.Set(0,argument,0);
            overlay.combiner.Set(1,1,1);overlay.samplers[0].u=overlay.samplers[0].v=TextureAddress::Clamp;
            overlay.samplers[0].min=overlay.samplers[0].mag=TextureFilter::Point;overlay.samplers[0].mip=TextureMipFilter::None;
            std::vector<materials::Vertex> vertices;vertices.reserve(quads.size()*6);
            for(const auto& q:quads){std::array<materials::Vertex,4> corners;
                for(unsigned i=0;i<4;++i){auto& v=corners[i];v.position={(i&1?q.right:q.left)-0.5f,(i&2?q.bottom:q.top)-0.5f,0,1};
                    v.uv[0]={i&1?q.u1:q.u0,i&2?q.v1:q.v0,0,1};
                    v.diffuse={float((q.color>>16)&255)/255,float((q.color>>8)&255)/255,float(q.color&255)/255,float(q.color>>24)/255};}
                for(unsigned index:{0u,1u,2u,2u,1u,3u})vertices.push_back(corners[index]);}
            if(!vertices.empty())Record(vertices,{},DkIdxFormat_Uint16,unsigned(vertices.size()),0,DkPrimitive_Triangles,&overlay);
        };
        font_session=session;return session;
    }
    ~Impl(){
        diagnostic::Record("begin","D.DekoDevice.impl_body");
        bool cleanup_ok=Healthy();
        lifetime->owner=nullptr;
        if(queue && !WaitForIdle()){cleanup_ok=false;queue=nullptr;} // Failed wait cannot retire GPU resource owners; close the channel first.
        commands=nullptr;ReleaseCompleted();completed_blocks.Clear();gamma.Close();
        if(surface_session)surface_session->Close();surface_session.reset();
        try{presentation_state.Release();}catch(...){cleanup_ok=false;std::fprintf(stderr,"native presentation teardown failed\n");}
        if(font_session)font_session->Close();font_session.reset();cursor_texture.reset();cursor_icon.reset();
        state.Close();if(texture_session)texture_session->Shutdown();texture_session.reset();queue=nullptr;texture_store.reset();RestoreWindow();
        diagnostic::Record(cleanup_ok?"ok":"failed","D.DekoDevice.impl_body","device/member destruction follows this body",cleanup_ok?0:-1);
    }
};
DekoDevice::DekoDevice(SwitchWindow& window,std::uint32_t bytes):impl_(std::make_unique<Impl>(window,bytes)){
    window.BindGeometry(this,[this](std::int32_t width,std::int32_t height){
        auto value=impl_->Targets().value;value.BackBufferWidth=width;value.BackBufferHeight=height;
        CheckDeviceResult(ResetPresentation(value),"native window resize presentation");
    });
}
DekoDevice::~DekoDevice(){impl_->window.UnbindGeometry(this);const auto result=AbortNativeFrame();if(result)std::fprintf(stderr,"native frame cleanup failed: %08x\n",unsigned(result));}
CreationParameters DekoDevice::ReadCreationParameters(){
    if(!impl_->device || !impl_->queue || !impl_->programs->VertexReady())throw Unsupported("native hardware device not created");
    // Native adapter zero is this hardware device; no COM/Win32 identity or
    // Windows CPU/mixed vertex-processing creation flags are impersonated.
    return {0,1,0,impl_->window.Identity()};
}
static std::uint32_t MeasureDisplayRefresh(ViDisplay& display){
    Event event{};
    CheckNx(viGetDisplayVsyncEvent(&display,&event),"viGetDisplayVsyncEvent");
    struct EventOwner {Event& event;~EventOwner(){eventClose(&event);}} event_owner{event};
    std::array<std::uint64_t,9> timestamps{};
    for(auto& timestamp:timestamps){
        if(!event.autoclear)CheckNx(eventClear(&event),"display VBlank clear");
        CheckNx(eventWait(&event,250'000'000),"display VBlank wait");
        timestamp=srhd_awa::platform::clock::Nanoseconds();
    }
    return presentation::RefreshFromVblanks(timestamps);
}
DisplayMode DekoDevice::ReadAdapterDisplayMode(std::uint32_t adapter){
    if(adapter)throw std::invalid_argument("native adapter ordinal");
    if(!impl_->window.display_)throw Unsupported("native display query requires explicit VI display/window binding");
    impl_->window.WaitForDrawable();auto& display=impl_->window.display_->impl_->backend.display;
    diagnostic::Record("begin","VI.owner.query_mode","reuse live display; no reopen/close");
    s32 width{},height{};CheckNx(viGetDisplayResolution(&display,&width,&height),"viGetDisplayResolution");
    if(width<=0 || height<=0 || width>16384 || height>16384)throw std::invalid_argument("native VI display extent");
    // VI does not return a D3D scanout format. Report the actual native layer
    // buffer format, which is what ApplyVideoParams can choose/reset here.
    const auto format=impl_->window.NativeWindow().format;PixelFormat native;
    if(format==PIXEL_FORMAT_RGBA_8888 || format==PIXEL_FORMAT_BGRA_8888)native=PixelFormat::Argb8;
    else if(format==PIXEL_FORMAT_RGBX_8888)native=PixelFormat::Xrgb8;
    else if(format==PIXEL_FORMAT_RGB_565)native=PixelFormat::Rgb565;
    else throw Unsupported("native layer display format unsupported");
    diagnostic::Metric("VI.display_width",width);diagnostic::Metric("VI.display_height",height);
    diagnostic::Record("ok","VI.owner.query_mode");
    // Zero lets VI retain the system-selected timing without opening a VBlank event.
    return {unsigned(width),unsigned(height),0,native};
}
DeviceResult DekoDevice::CheckMultisample(std::uint32_t adapter,std::uint32_t type,PixelFormat format,bool windowed,std::uint32_t samples){return presentation::Multisample(adapter,type,format,windowed,samples);}
DeviceResult DekoDevice::ResetPresentation(Presentation& value){
    if(!impl_->state.Outstanding())throw Unsupported("native Reset requires captured presentation owner");
    std::uint32_t refresh{};
    if(value.FullScreen_RefreshRateInHz){
        if(!impl_->window.display_)return presentation::NotAvailable;
        try {
            impl_->window.WaitForDrawable();
            refresh=MeasureDisplayRefresh(impl_->window.display_->impl_->backend.display);
            diagnostic::Metric("VI.refresh_hz",refresh);
        } catch(const std::exception& error) {
            std::fprintf(stderr,"[MATRIX_PRESENT] explicit refresh unavailable: %s\n",error.what());
            return presentation::NotAvailable;
        }
    }
    const auto result=impl_->Reset(value,refresh);
    std::fprintf(stderr,"native presentation Reset %ux%u result=%08x\n",value.BackBufferWidth,value.BackBufferHeight,unsigned(result));return result;
}
WindowRect DekoDevice::DrawableExtent()const noexcept{return impl_->extent;}
DeviceResult DekoDevice::SetTextureStageState(std::uint32_t s,TextureStageRegister r,std::uint32_t v){auto& state=impl_->state.Edit();if(unsigned(r)==11 || unsigned(r)==24)state.vertex.Stage(s,unsigned(r),v);else state.combiner.Set(s,unsigned(r),v);return 0;}
std::uint32_t DekoDevice::ReadTextureStageState(std::uint32_t s,TextureStageRegister r){const auto& state=impl_->state.Read();if(unsigned(r)==11 || unsigned(r)==24)return state.vertex.Stage(s,unsigned(r));return state.combiner.Get(s,unsigned(r));}
DeviceResult DekoDevice::SetTextureMatrix(std::uint32_t s,const WorldMatrix& m){if(s>=8)throw std::out_of_range("texture transform stage");impl_->state.Edit().vertex.Transform(16+s,m);return 0;}
DeviceResult DekoDevice::SetWorldTransform(const WorldMatrix& m){return NativeTransform(256,m);}
WorldMatrix DekoDevice::ReadWorldTransform(){return impl_->state.Read().vertex.Transform(256);}
DeviceResult DekoDevice::NativeTransform(std::uint32_t t,const WorldMatrix& m){impl_->state.Edit().vertex.Transform(t,m);return 0;}
DeviceResult DekoDevice::SetFixedVertexLayout(std::uint32_t fvf){impl_->state.Edit().vertex.Layout(fvf);return 0;}
DeviceResult DekoDevice::SetVideoViewport(const VideoViewport& v){impl_->state.Edit().vertex.Viewport(v);return 0;}
VideoViewport DekoDevice::NativeReadViewport()const{return impl_->state.Read().vertex.Viewport();}
DeviceResult DekoDevice::NativeCooperativeLevel()const{
    // Query the real queue; never synthesize an OK state after a GPU failure.
    if(!impl_->Healthy())return presentation::DeviceLost;
    if(!impl_->presentation_state.Ready())return static_cast<DeviceResult>(0x88760869u);
    return DeviceSuccess;
}
std::uint32_t DekoDevice::NativeRasterCaps()const{
    if(!impl_->programs || !impl_->programs->VertexReady())throw Unsupported("native pixel fog shader pair unavailable");
    return materials::PixelFogCaps;
}
std::uint32_t DekoDevice::NativeStencilCaps()const{
    if(!impl_->programs || !impl_->programs->VertexReady())throw Unsupported("native stencil/flat shader pair unavailable");
    return srhd_awa::matrixgame::NativeStencilCaps;
}
DeviceResult DekoDevice::SetVideoMaterial(const VideoMaterial& m){impl_->state.Edit().vertex.Material(m);return 0;}
DeviceResult DekoDevice::SetVideoLight(std::uint32_t i,const VideoLight& l){impl_->state.Edit().vertex.Light(i,l);return 0;}
DeviceResult DekoDevice::EnableVideoLight(std::uint32_t i,bool on){impl_->state.Edit().vertex.EnableLight(i,on);return 0;}
DeviceResult DekoDevice::SetSamplerState(std::uint32_t i,SamplerRegister r,std::uint32_t v){impl_->state.Edit().Sampler(i,unsigned(r),v);return DeviceSuccess;}
std::uint32_t DekoDevice::ReadSamplerState(std::uint32_t i,SamplerRegister r){return impl_->state.Read().Sampler(i,unsigned(r));}
DeviceResult DekoDevice::SetRenderState(RasterRegister r,std::uint32_t v){impl_->state.Edit().Render(unsigned(r),v,impl_->optimization_mask&RetainCombinerOnFactorChange);return DeviceSuccess;}
std::uint32_t DekoDevice::ReadRenderState(RasterRegister r){return impl_->state.Read().Render(unsigned(r));}
NativeStateStore& DekoDevice::StoredStates(){return impl_->state;}
DeviceResult DekoDevice::ClearTexture(std::uint32_t i){auto& state=impl_->state.Edit();state.textures.at(i).reset();state.combiner.Bind(i,false);return 0;}
bool DekoDevice::TextureBound(std::uint32_t i){return impl_->state.Read().combiner.Bound().at(i);}
DeviceResult DekoDevice::BindBorrowedTexture(std::uint32_t i,void* texture){
    if(!texture)return ClearTexture(i);
    if(i>=8)throw std::out_of_range("native texture sampler");
    auto resource=native_texture::Find(texture);
    if(resource->session!=impl_->texture_session)throw std::invalid_argument("native texture belongs to another device");
    (void)native_texture::Resident(resource); // Failure leaves the old binding intact.
    auto& state=impl_->state.Edit();state.textures[i]=std::move(resource);state.combiner.Bind(i,true);return 0;
}
DeviceResult DekoDevice::BindStagingVertex(std::uint32_t stream,buffers::VertexBuffer* buffer,std::uint32_t offset,std::uint32_t stride){
    return native_staging::BindVertex(stream,buffer,offset,stride);
}
DeviceResult DekoDevice::BindStagingIndex(buffers::IndexBuffer* buffer){return native_staging::BindIndex(buffer);}
namespace {
DkPrimitive NativePrimitive(std::uint32_t p){switch(p){case 1:return DkPrimitive_Points;case 2:return DkPrimitive_Lines;case 3:return DkPrimitive_LineStrip;case 4:return DkPrimitive_Triangles;case 5:return DkPrimitive_TriangleStrip;case 6:return DkPrimitive_TriangleFan;default:throw Unsupported("native primitive topology");}}
}
DeviceResult DekoDevice::NativeDraw(std::uint32_t kind,std::uint32_t start,std::uint32_t primitives){
    ProfileScope timing(impl_->diagnostics.vertex_decode);
    const auto elements=staging_draw::ElementCount(kind,primitives);if(!elements)return 0;
    if(elements>Impl::frame_budget/sizeof(materials::Vertex))throw std::length_error("native vertex draw budget");
    const auto binding=buffers::Current().Vertex();staging_draw::VertexRange(binding,start,elements);
    const auto bytes=binding.buffer->Storage().subspan(binding.offset+std::uint64_t(start)*binding.stride,elements*binding.stride);
    const auto& vertex_state=impl_->state.Read().vertex;vertex_state.ValidateDecode(bytes,binding.stride);
    auto* cache=impl_->DecodedGeometry();
    std::optional<NativeGeometryCache::Key> key;
    if((cache || (impl_->optimization_mask&KeepResidentGeometry)) && !binding.buffer->Dynamic() && !binding.buffer->Locked() &&
        binding.offset<=UINT32_MAX && binding.stride<=UINT32_MAX){
        key.emplace(NativeGeometryCache::Key{{binding.buffer->Id(),binding.buffer->Version(),0,0},
            std::uint32_t(binding.offset),std::uint32_t(binding.stride),vertex_state.Layout(),
            0,start,std::uint32_t(elements),0,0});
        if(auto stable=impl_->FindResident(*key)){
            timing.Stop();
            impl_->Record({},{},DkIdxFormat_Uint16,elements,0,NativePrimitive(kind),nullptr,nullptr,&*stable,true);
            return 0;
        }
        if(auto vertices=cache?cache->Find(*key):nullptr){
            ++impl_->diagnostics.decoded_geometry_hits;
            impl_->diagnostics.decoded_geometry_hit_bytes+=vertices->size()*sizeof(materials::Vertex);
            timing.Stop();impl_->RecordStatic(&*key,*vertices,{},DkIdxFormat_Uint16,elements,0,NativePrimitive(kind),false);return 0;
        }
    }
    auto lease=impl_->vertex_scratch.AcquireForOverwrite(bytes.size()/binding.stride);auto& vertices=lease.Values();vertex_state.DecodeInto(vertices,bytes,binding.stride);
    if(key && cache)cache->Publish(*key,vertices);
    timing.Stop();impl_->RecordStatic(key?&*key:nullptr,vertices,{},DkIdxFormat_Uint16,elements,0,NativePrimitive(kind),false);return 0;
}
DeviceResult DekoDevice::NativeDrawUP(std::uint32_t kind,std::uint32_t primitives,std::span<const std::byte> bytes,std::uint32_t stride){
    ProfileScope timing(impl_->diagnostics.vertex_decode);
    const auto elements=staging_draw::ElementCount(kind,primitives);if(!elements)return 0;
    if(elements>Impl::frame_budget/sizeof(materials::Vertex) || std::uint64_t(stride)*elements!=bytes.size())throw std::length_error("native immediate draw extent");
    const auto& vertex_state=impl_->state.Read().vertex;vertex_state.ValidateDecode(bytes,stride);
    auto lease=impl_->vertex_scratch.AcquireForOverwrite(bytes.size()/stride);auto& vertices=lease.Values();vertex_state.DecodeInto(vertices,bytes,stride);
    timing.Stop();impl_->Record(vertices,{},DkIdxFormat_Uint16,elements,0,NativePrimitive(kind));return 0;
}
DeviceResult DekoDevice::NativeDrawIndexed(std::uint32_t kind,int base,std::uint32_t minimum,std::uint32_t count,std::uint32_t start,std::uint32_t primitives){
    ProfileScope timing(impl_->diagnostics.vertex_decode);
    const auto elements=staging_draw::ElementCount(kind,primitives);if(!elements)return 0;
    if(count>Impl::frame_budget/sizeof(materials::Vertex) || minimum>std::uint32_t(std::numeric_limits<int>::max()))throw std::length_error("native indexed vertex extent");
    if(elements>Impl::frame_budget/2)throw std::length_error("native index draw budget");
    auto& context=buffers::Current();
    const auto binding=context.Vertex();const auto* index=context.Index();
    const unsigned width=index?unsigned(index->Width()):0;
    const auto index_format=width==2?DkIdxFormat_Uint16:DkIdxFormat_Uint32;
    const auto primitive=NativePrimitive(kind);
    std::optional<NativeGeometryCache::Key> key;
    std::optional<ProfileScope> retry_decode;
    const bool reuse_validation=impl_->optimization_mask&ReuseIndexedValidation;
    const auto validate=[&]{
        staging_draw::ValidateIndexed(context,kind,base,minimum,count,start,primitives,impl_->optimization_mask&ContiguousVertexProof,
            impl_->optimization_mask&BlockIndexValidation);
    };
    if(!reuse_validation)validate();
    if((impl_->optimization_mask&CacheIndexedGeometry) && !impl_->tried_geometry_cache){
        impl_->tried_geometry_cache=true;
        impl_->indexed_geometry.reset(new(std::nothrow) NativeGeometryCache(impl_->optimization_mask&AssociativeGeometry));
    }
    // Map exposes writable bytes before Unmap advances the generation. A
    // mapped resource must never qualify for a cached validation.
    if((impl_->optimization_mask&CacheIndexedGeometry) && impl_->indexed_geometry && binding.buffer && index &&
        !binding.buffer->Locked() && !index->Locked() && binding.offset<=UINT32_MAX && binding.stride<=UINT32_MAX){
        key.emplace(NativeGeometryCache::Key{{binding.buffer->Id(),binding.buffer->Version(),index->Id(),index->Version()},
            std::uint32_t(binding.offset),std::uint32_t(binding.stride),impl_->state.Read().vertex.Layout(),
            std::uint32_t(base),minimum,count,start,std::uint32_t(elements)});
        const auto slot=NativeGeometryCache::Index(*key);
        if(!binding.buffer->Dynamic() && !index->Dynamic()){
            if(auto stable=impl_->FindResidentAt(*key,slot)){
                timing.Stop();
                impl_->Record({},{},index_format,elements,-int(minimum),primitive,nullptr,nullptr,&*stable,true);
                return 0;
            }
        }
        if(const auto* cached=impl_->indexed_geometry->FindAt(*key,slot)){
            const auto geometry=*cached;
            timing.Stop();
            if(impl_->Record({},{},index_format,elements,-int(minimum),primitive,nullptr,&*key,&geometry)){
                if(reuse_validation)++impl_->diagnostics.geometry_validations_reused;
                return 0;
            }
            retry_decode.emplace(impl_->diagnostics.vertex_decode);
        }
    }
    const bool static_eligible=key && !binding.buffer->Dynamic() && !index->Dynamic();
    auto* cache=static_eligible?impl_->DecodedGeometry():nullptr;
    if(cache){
        if(const auto vertices=cache->Find(*key)){
            const auto indices=index->Storage().subspan(std::uint64_t(start)*width,elements*width);
            ++impl_->diagnostics.decoded_geometry_hits;
            impl_->diagnostics.decoded_geometry_hit_bytes+=vertices->size()*sizeof(materials::Vertex);
            timing.Stop();if(retry_decode)retry_decode->Stop();
            impl_->RecordStatic(&*key,*vertices,indices,index_format,elements,-int(minimum),primitive,true);
            return 0;
        }
    }
    auto* range_cache=(cache && count>=32 && count<=NativeDecodedGeometryCache<materials::Vertex>::EntryLimit/sizeof(materials::Vertex)
        && (impl_->optimization_mask&ReuseDecodedVertexRanges))?cache:nullptr;
    const bool may_fuse=reuse_validation && (impl_->optimization_mask&FusedIndexedGather);
    const auto contiguous=(may_fuse || range_cache)
        ?staging_draw::ContiguousIndexedVertices(binding,base,minimum,count):std::span<const std::byte>{};
    std::optional<NativeGeometryCache::Key> range_key;
    if(range_cache && !contiguous.empty()){
        const auto origin=std::size_t(contiguous.data()-binding.buffer->Storage().data());
        if(origin<=UINT32_MAX){
            // The snapshot includes every vertex in this byte range. Index
            // validation for the current draw remains separate.
            range_key.emplace(NativeGeometryCache::Key{{key->source[0],key->source[1],0,0},
                std::uint32_t(origin),key->stride,key->layout,0,0,count,0,0});
            if(const auto vertices=range_cache->FindRange(*range_key)){
                if(reuse_validation)validate();
                const auto indices=index->Storage().subspan(std::uint64_t(start)*width,elements*width);
                ++impl_->diagnostics.decoded_vertex_range_hits;
                impl_->diagnostics.decoded_vertex_range_hit_bytes+=vertices->size()*sizeof(materials::Vertex);
                timing.Stop();if(retry_decode)retry_decode->Stop();
                impl_->RecordStatic(&*key,*vertices,indices,index_format,elements,-int(minimum),primitive,true);
                return 0;
            }
        }
    }
    const bool fuse_gather=may_fuse && !contiguous.empty();
    if(reuse_validation && !fuse_gather)validate();
    const auto indices=fuse_gather?staging_draw::ValidatedIndexBytes(index,start,elements):
        index->Storage().subspan(std::uint64_t(start)*width,elements*width);
    const auto& vertex_state=impl_->state.Read().vertex;
    if(binding.stride<vertex_state.Stride()){
        // An invalid index keeps priority over a malformed vertex stride.
        if(fuse_gather)validate();
        throw std::invalid_argument("FVF staging single vertex stride/range");
    }
    const bool reuse_vertex_storage=(impl_->optimization_mask&ReuseIndexedVertexStorage) && elements>=count;
    auto vertex_lease=impl_->vertex_scratch.AcquireForIndexed(count,reuse_vertex_storage);
    const auto vertices=std::span{vertex_lease.Values()}.first(count);
    NativeVertexMarks decoded(count,impl_->vertex_marks_scratch);
    // The following decode loop is callback-free and read-only for state/VB.
    // Each visited index is validated and the draw's stride is checked above.
    if(fuse_gather){
        staging_draw::VisitIndexedVertices(indices,width,minimum,count,true,[&](std::uint32_t local){
            if(decoded.MarkFirst(local))
                vertex_state.DecodeValidated(vertices[local],contiguous.data()+std::size_t(local)*binding.stride);
        });
        ++impl_->diagnostics.fused_index_draws;
        impl_->diagnostics.fused_index_elements+=elements;
    }else{
        const auto vertex_bytes=binding.buffer->Storage();
        staging_draw::VisitIndexedVertices(indices,width,minimum,count,false,[&](std::uint32_t local){
            if(decoded.MarkFirst(local)){
                const auto offset=binding.offset+std::uint64_t(std::int64_t(base)+minimum+local)*binding.stride;
                vertex_state.DecodeValidated(vertices[local],vertex_bytes.data()+offset);
            }
        });
    }
    const auto reused_prefix=vertex_lease.ReusedPrefix();
    if(reused_prefix){
        const auto reset=decoded.VisitUnmarkedPrefix(reused_prefix,[vertices](std::size_t first,std::size_t length){
            std::fill_n(vertices.data()+first,length,materials::Vertex{});
        });
        impl_->diagnostics.indexed_vertex_defaults_omitted+=reused_prefix-reset;
    }
    if(cache)cache->Publish(*key,vertices);
    if(range_key && elements>=count && decoded.Covers(count))
        range_cache->PublishRange(*range_key,*key);
    // Binding begins at the declared minimum; indices and their order stay
    // unchanged. The GPU base compensates this upload view's byte origin.
    timing.Stop();if(retry_decode)retry_decode->Stop();
    if(static_eligible)impl_->RecordStatic(&*key,vertices,indices,index_format,elements,-int(minimum),primitive,true);
    else impl_->Record(vertices,indices,index_format,elements,-int(minimum),primitive,nullptr,key?&*key:nullptr);
    return 0;
}
void DekoDevice::SetVertexLayout(std::uint32_t fvf){(void)SetFixedVertexLayout(fvf);}
void DekoDevice::Emit(const MeshRange& range){if(range.index_count%3)throw std::invalid_argument("original VO triangle count");(void)NativeDrawIndexed(4,range.base_vertex,range.minimum_vertex,range.vertex_count,range.first_index,range.index_count/3);}
bool DekoDevice::HasNativeFrame()const noexcept{return bool(impl_->frame);}
std::span<std::uint32_t> DekoDevice::PrepareCampaignInput(std::size_t words){
    auto& v=*impl_;
    if(v.frame || v.recording || !v.Healthy())throw Unsupported("campaign compute requires idle graphics device");
    if(!v.campaign_compute)v.campaign_compute=std::make_unique<CampaignCompute>(v.device);
    return v.campaign_compute->PrepareInput(words);
}
std::span<std::uint32_t> DekoDevice::PrepareCampaignOutput(std::size_t words){
    auto& v=*impl_;
    if(v.frame || v.recording || !v.Healthy())throw Unsupported("campaign compute requires idle graphics device");
    if(!v.campaign_compute)v.campaign_compute=std::make_unique<CampaignCompute>(v.device);
    return v.campaign_compute->PrepareOutput(words);
}
void DekoDevice::DispatchCampaignPlanet(std::span<const std::uint32_t> input,unsigned pairs,unsigned height){
    auto& v=*impl_;
    if(v.frame || v.recording || !v.Healthy())throw Unsupported("campaign planet compute requires idle graphics device");
    if(!v.campaign_compute)throw Unsupported("campaign compute output has not been prepared");
    v.campaign_compute->Dispatch(CampaignComputeProgram::Planet,input,pairs,height);
}
void DekoDevice::DispatchCampaignAlpha(std::span<const std::uint32_t> input,unsigned pairs,unsigned height){
    auto& v=*impl_;
    if(v.frame || v.recording || !v.Healthy())throw Unsupported("campaign alpha compute requires idle graphics device");
    if(!v.campaign_compute)throw Unsupported("campaign compute output has not been prepared");
    v.campaign_compute->Dispatch(CampaignComputeProgram::Alpha,input,pairs,height);
}
void DekoDevice::DispatchCampaignSprites(std::span<const std::uint32_t> input,unsigned pairs,unsigned height){
    auto& v=*impl_;
    if(v.frame || v.recording || !v.Healthy() || !v.campaign_compute)throw Unsupported("campaign sprite compute requires prepared buffers and idle graphics device");
    v.campaign_compute->Dispatch(CampaignComputeProgram::Sprite,input,pairs,height);
}
void* DekoDevice::AllocateCampaignFrame(const void* owner,int width,int height,int pitch){
    auto& v=*impl_;
    if(v.frame || v.recording || !v.Healthy())return nullptr;
    if(!v.campaign_compute)v.campaign_compute=std::make_unique<CampaignCompute>(v.device);
    return v.campaign_compute->AllocateFrame(owner,width,height,pitch);
}
bool DekoDevice::ReleaseCampaignFrame(const void* owner,const void* pixels)noexcept{
    auto& v=*impl_;return v.campaign_compute && v.campaign_compute->ReleaseFrame(owner,pixels);
}
bool DekoDevice::MatchesCampaignFrame(const void* pixels,int width,int height,int pitch)const noexcept{
    auto& v=*impl_;return v.campaign_compute && v.campaign_compute->MatchesFrame(pixels,width,height,pitch);
}
void DekoDevice::DispatchCampaignFrame(CampaignComputeProgram program,std::span<const std::uint32_t> input,
                                      const void* pixels,int width,int height,const CampaignFrameLayout& layout){
    auto& v=*impl_;
    if(v.frame || v.recording || !v.Healthy() || !v.campaign_compute)throw Unsupported("campaign frame compute requires idle graphics device");
    v.campaign_compute->DispatchFrame(program,input,pixels,width,height,layout);
}
bool DekoDevice::PrepareLoadingProgress(){
    auto& v=*impl_;
    if(!v.frame)return true;
    if(!v.frame.CanAdoptOffscreen(v.recording,v.image_slot>=0) || v.primary_readback || v.presentation_readback)
        return false;
    CompleteNativeInitializationWork();
    return !v.frame;
}
void DekoDevice::AcquireNativeFrame(){
    auto& v=*impl_;
    if(v.frame){
        if(!v.frame.CanAdoptOffscreen(v.recording,v.image_slot>=0)){
            std::fprintf(stderr,"native frame conflict: recording=%d slot=%d scene_closed=%d\n",
                int(v.recording),v.image_slot,int(v.frame.CanAdoptOffscreen(true,false)));
            throw std::logic_error("native frame already acquired");
        }
        // Takt can record a completed offscreen scene before Draw. Preserve
        // its commands and transition to the primary target in the same frame.
        static unsigned logged{};
        if(logged++<3)std::fprintf(stderr,"native frame: adopting pending offscreen commands\n");
    }
    // Native frame entry binds the display without changing the original
    // game viewport; only the explicit D3D-style SetTarget resets viewport.
    v.surface_session->color=v.surface_session->primary_color;v.surface_session->depth=v.surface_session->primary_depth;
    v.StartRecording();v.BindTargets(true);
}
void DekoDevice::BeginNativeFrame(std::uint32_t argb){
    AcquireNativeFrame();
    ClearNativeFrame(argb);
}
void DekoDevice::BeginNativeCanvasFrame(void* texture,std::span<const std::byte> pixels,int pitch,std::uint32_t argb){
    auto& v=*impl_;
    if(native_texture::Find(texture)->session!=v.texture_session)
        throw std::invalid_argument("native canvas belongs to another device");
    v.window.WaitForDrawable();
    if(v.frame || v.recording)throw std::logic_error("native canvas requires an idle frame");
    native_texture::RefreshCanvas(texture,pixels,pitch);
    // The streamed upload synchronously completed this same queue. Binding
    // the already-resident image only updates the CPU state.
    CheckDeviceResult(BindBorrowedTexture(0,texture),"Rangers canvas bind RGB565");
    v.surface_session->color=v.surface_session->primary_color;
    v.surface_session->depth=v.surface_session->primary_depth;
    v.StartRecording(Impl::FrameEntry::CanvasUploadCompleted);
    v.BindTargets(true);
    ClearNativeFrame(argb);
}
void DekoDevice::ClearNativeFrame(std::uint32_t argb){
    auto& v=*impl_;
    v.draw_command_state.Invalidate();
    v.commands.clearColor(0,DkColorMask_RGBA,float((argb>>16)&255)/255,float((argb>>8)&255)/255,float(argb&255)/255,float(argb>>24)/255);
    v.commands.clearDepthStencil(true,1.f,v.Targets().value.AutoDepthStencilFormat==PixelFormat::Depth24Stencil8?0xff:0,0);
    v.command_pages.Check();
}
void DekoDevice::PresentNativeFrame(){
    diagnostic::Operation trace("GPU.Present.submit_wait");
    auto& v=*impl_;v.frame.RequirePresent();v.BindTargets(true);
    struct PresentScope {bool& flag;explicit PresentScope(bool& f):flag(f){flag=true;}~PresentScope(){flag=false;}} scope{v.presenting};
    const auto aim_sample=v.DrawCursor();
    if(v.primary_readback){
        diagnostic::Operation readback("GPU.primary.before_Present");
        auto callback=std::move(v.primary_readback);v.primary_readback={};
        // Read while image_slot still names the acquired image. Reading after
        // Present would select slot zero and could capture an unrelated image.
        const auto pixels=v.surface_session->read(v.surface_session->primary_color);
        callback(pixels,v.Targets().value.BackBufferWidth,v.Targets().value.BackBufferHeight);
        v.BindTargets(true); // Readback completed/flushed recording, not this frame.
    }
    {diagnostic::Operation gamma_trace("GPU.presentation_gamma");
    auto& targets=v.Targets();const auto ramp=v.gamma.Read(0);
    const bool identity=(v.optimization_mask&SkipIdentityGamma) && IsIdentityGamma(ramp);
    const auto prepare=[&]{return v.gamma_program->Prepare(targets.images->scene[v.image_slot],ramp,identity);};
    const DekoGammaProgram::Packet* packet;
    if(v.optimization_mask&ReuseGammaPackets){
        bool reused=false;
        packet=&targets.gamma_packets.Get(v.image_slot,ramp,prepare,reused,identity);
        if(reused)++v.diagnostics.gamma_packet_reuses;
    }else{
        v.gamma_packet=prepare();packet=&v.gamma_packet;
    }
    if(identity)++v.diagnostics.identity_gamma_frames;
    const auto& p=targets.value;
    v.draw_command_state.Invalidate();
    v.primary_target_binding.Invalidate();
    v.gamma_program->Record(v.commands,*packet,targets.images->color[v.image_slot],p.BackBufferWidth,p.BackBufferHeight);}
    v.command_pages.Check();v.commands.barrier(DkBarrier_Full,DkInvalidateFlags_L2Cache);
    const auto list=v.command_pages.FinishForSubmission([&]{return v.commands.finishList();});
    v.queue.submitCommands(list);++v.diagnostics.queue_submissions;v.frame.Submitted();
    if(v.presentation_readback){
        diagnostic::Operation readback("GPU.presentation.after_gamma");
        auto callback=std::move(v.presentation_readback);v.presentation_readback={};
        v.queue.flush();{ProfileScope wait(v.diagnostics.gamma_readback_gpu_wait);if(!v.WaitForIdle())throw std::runtime_error("native gamma readback queue error");}
        const auto& p=v.Targets().value;
        if(p.BackBufferFormat!=PixelFormat::Argb8 && p.BackBufferFormat!=PixelFormat::Xrgb8)throw Unsupported("diagnostic presentation readback requires 32-bit color");
        auto pixels=v.texture_store->ReadImage(v.Targets().images->color[v.image_slot],p.BackBufferWidth,p.BackBufferHeight,4);
        for(std::size_t i=0;i<pixels.size();i+=4)std::swap(pixels[i],pixels[i+2]);
        callback(pixels,p.BackBufferWidth,p.BackBufferHeight);
    }
    const auto completed_slot=v.image_slot;
    v.queue.presentImage(v.Targets().swapchain,v.image_slot);v.image_slot=-1;
    // WaitForIdle flushes its completion fence and all preceding submissions.
    if(!(v.optimization_mask&ReuseDrawArena))v.queue.flush();
    std::uint64_t present_wait_us{};
    {ProfileScope wait(v.diagnostics.present_gpu_wait);if(!v.WaitForIdle())throw std::runtime_error("native presentation queue error");present_wait_us=wait.Stop();}++v.diagnostics.presents;
    if(aim_sample)frame_profiler::Observe(frame_profiler::Component::LateAimToPresentComplete,
        profile_clock::ElapsedMicroseconds(*aim_sample,profile_clock::Now()));
    v.screenshot_frame.Presented(completed_slot,v.Targets().value.BackBufferCount);
    v.ReleaseCompleted();v.batch.Retired();v.frame.Presented();v.state.Frame(false);
    const bool earlier=v.early_submission.EarlierOnGpuWait();
    v.early_submission.Presented(v.visible_frame_draws,(v.optimization_mask&EarlierSubmissionOnGpuWait)?present_wait_us:0);
    if(earlier!=v.early_submission.EarlierOnGpuWait())std::fprintf(stderr,"[MATRIX_GPU_SCHED] early_gpu_wait=%s last_wait_us=%llu draws=%llu\n",
        v.early_submission.EarlierOnGpuWait()?"active":"normal",(unsigned long long)present_wait_us,(unsigned long long)v.visible_frame_draws);
    if(v.resident_geometry)v.resident_geometry->FrameCompleted();
}
void DekoDevice::SetDrawDrainSdkFlush(bool enabled)noexcept{impl_->draw_drain_sdk_flush=enabled;}
std::uint64_t DekoDevice::ExchangeOptimizationMask(std::uint64_t mask)noexcept{
    return impl_->optimization_mask.Exchange(mask);
}
std::uint64_t DekoDevice::OptimizationMask()const noexcept{return impl_->optimization_mask;}
DekoDevice::DiagnosticCounters DekoDevice::Diagnostics()const noexcept{
    auto result=impl_->diagnostics;result.queue_healthy=impl_->Healthy();
    result.block_pool_hits=impl_->completed_blocks.hits;result.block_pool_misses=impl_->completed_blocks.misses;result.block_pool_bytes=impl_->completed_blocks.Bytes();
    result.block_pool_larger_hits=impl_->completed_blocks.larger_hits;
    result.sdk_warnings=diagnostic_sdk_warnings.load();
    if(impl_->texture_store){result.texture_capacity=impl_->texture_store->Capacity();result.texture_free=impl_->texture_store->Free();}
    return result;
}
void DekoDevice::RequestPrimaryReadback(PrimaryReadback callback){
    if(!callback || impl_->primary_readback)throw std::logic_error("invalid/duplicate pending primary readback");
    impl_->primary_readback=std::move(callback);
}
void DekoDevice::RequestPresentationReadback(PrimaryReadback callback){
    if(!callback || impl_->presentation_readback)throw std::logic_error("invalid/duplicate pending presentation readback");
    impl_->presentation_readback=std::move(callback);
}
native_form::ScreenshotPixels DekoDevice::CaptureScreenshot(){
    auto& v=*impl_;
    if(!v.presentation_state.Ready())throw Unsupported("screenshot requires active native presentation");
    const int slot=v.screenshot_frame.Require(v.Busy() || v.recording,v.Healthy());
    {ProfileScope wait(v.diagnostics.screenshot_gpu_wait);v.queue.waitIdle();}
    if(!v.Healthy())throw Unsupported("screenshot queue completion failed");
    const auto& p=v.Targets().value;
    const auto format=p.BackBufferFormat==PixelFormat::Rgb565?native_form::ScreenshotFormat::Rgb565:native_form::ScreenshotFormat::Rgba8;
    const unsigned bpp=format==native_form::ScreenshotFormat::Rgb565?2:4;
    native_form::ScreenshotPixels image{p.BackBufferWidth,p.BackBufferHeight,p.BackBufferWidth*bpp,format,{}};
    image.bytes=v.texture_store->ReadImage(v.Targets().images->scene[slot],image.width,image.height,bpp);
    return image;
}
DeviceResult DekoDevice::AbortNativeFrame()noexcept{
    // Both callbacks borrow frame/session state. Cancel before every early
    // return too, so a failed frame cannot deliver a stale request after recovery.
    auto& v=*impl_;v.screenshot_frame.Invalidate();v.primary_readback={};v.presentation_readback={};if(!v.queue || !v.Healthy())return presentation::DeviceLost;
    try{
        if(v.frame || v.image_slot>=0 || v.recording){{ProfileScope wait(v.diagnostics.abort_gpu_wait);if(!v.WaitForIdle())return presentation::DeviceLost;}
            if(v.image_slot>=0){NvMultiFence fence{};const auto result=nwindowCancelBuffer(&v.window.NativeWindow(),v.image_slot,&fence);if(result)return static_cast<DeviceResult>(result);}
            v.ReleaseCompleted();v.batch.Retired();v.image_slot=-1;v.frame.Abort();v.state.Frame(false);v.early_submission.Reset();}
        if(v.surface_session->color!=v.surface_session->primary_color)v.surface_session->Color(v.surface_session->primary_color);
        v.surface_session->Depth(v.surface_session->primary_depth);return DeviceSuccess;
    }catch(const std::bad_alloc&){return native_texture::OutOfMemory;}catch(...){return presentation::DeviceLost;}
}
DeviceResult DekoDevice::NativeClear(std::span<const ClearRectangle> rectangles,std::uint32_t flags,std::uint32_t argb,float depth,std::uint32_t stencil){
    auto& v=*impl_;v.state.Read().ValidateClear();v.surface_session->RequireDraw();const auto color=v.surface_session->color,ds=v.surface_session->depth;
    if((flags&6) && !ds)return presentation::InvalidCall;if((flags&4) && ds->desc.Format!=75)return presentation::InvalidCall;
    const auto plan=PlanNativeClear(v.state.Read().vertex.Viewport(),color->desc.Width,color->desc.Height,rectangles,flags,depth,stencil);
    v.BindTargets();v.frame.RequireClear();v.draw_command_state.Invalidate();
    for(const auto& r:plan){
        if(v.command_pages.NeedsDrain()){v.DrainBatch(BatchWaitCause::CommandSpace);v.BindTargets();}
        v.commands.setScissors(0,{{unsigned(r.left),unsigned(r.top),unsigned(r.right-r.left),unsigned(r.bottom-r.top)}});
        if(flags&1)v.commands.clearColor(0,DkColorMask_RGBA,float((argb>>(color->desc.Format==28?24:16))&255)/255,float((argb>>8)&255)/255,float(argb&255)/255,float(argb>>24)/255);
        if(flags&6)v.commands.clearDepthStencil(flags&2,depth,flags&4?0xff:0,stencil);v.command_pages.Check();}
    v.commands.setScissors(0,{{0,0,color->desc.Width,color->desc.Height}});v.command_pages.Check();return DeviceSuccess;
}
DeviceResult DekoDevice::NativeBeginScene(){impl_->StartRecording();impl_->frame.BeginScene();return DeviceSuccess;}
DeviceResult DekoDevice::NativeEndScene(){impl_->frame.RequireDraw();impl_->commands.barrier(DkBarrier_Full,DkInvalidateFlags_Image|DkInvalidateFlags_L2Cache);impl_->command_pages.Check();impl_->frame.EndScene();return DeviceSuccess;}
DeviceResult DekoDevice::NativePresent(){PresentNativeFrame();return DeviceSuccess;}
DeviceCaps DekoDevice::ReadCaps(){
    if(!impl_->programs || !impl_->programs->VertexReady())throw Unsupported("native material shader pair unavailable");
    return {false,8,16,1,8}; // Eight implemented cascade/sampler slots; one actual swapchain.
}
GammaRamp DekoDevice::ReadGamma(std::uint32_t index){return impl_->gamma.Read(index);}
void DekoDevice::ApplyCalibratedGamma(std::uint32_t index,const GammaRamp& value){
    if(!impl_->Healthy())throw Unsupported("native gamma submission on lost queue");
    // No system/monitor calibrator is installed in this application provider.
    // Apply the supplied WORD ramp directly, as the original CALIBRATE fallback.
    impl_->gamma.Apply(index,value);
}
void DekoDevice::RestoreGamma(std::uint32_t index,const GammaRamp& value)noexcept{impl_->gamma.Restore(index,value);}
std::uint64_t DekoDevice::AvailableTextureBytes(){return impl_->texture_store->Available();}
std::span<const std::byte> DekoDevice::TextFontAsset(unsigned id){return text_backend::native::OriginalAsset(id);}
std::shared_ptr<native_surfaces::Session> DekoDevice::SurfaceSession(){return impl_->surface_session;}
std::shared_ptr<native_texture::Session> DekoDevice::TextureSession(){return impl_->texture_session;}
std::shared_ptr<debug_font::native::Session> DekoDevice::DebugFontSession(){return impl_->Fonts();}
namespace {
class TargetAndRenderLease final:public DeviceStateLease {
    std::unique_ptr<DeviceStateLease> targets_,render_,gamma_;
public:
    TargetAndRenderLease(std::unique_ptr<DeviceStateLease> targets,std::unique_ptr<DeviceStateLease> render,std::unique_ptr<DeviceStateLease> gamma):targets_(std::move(targets)),render_(std::move(render)),gamma_(std::move(gamma)){}
    DeviceResult Restore()noexcept override{const auto result=targets_->Restore();const auto state_result=result?result:render_->Restore();const auto gamma_result=gamma_->Restore();return state_result?state_result:gamma_result;}
};
}
std::unique_ptr<DeviceStateLease> DekoDevice::CaptureState(){
    if(!impl_->presentation_state.Ready())throw Unsupported("capture requires live native presentation");
    auto targets=impl_->surface_session->Capture();auto render=impl_->state.Capture();
    auto gamma=impl_->gamma.Capture();
    return std::make_unique<presentation::RestoreLease>(impl_->lifetime,impl_->Targets().value,std::make_unique<TargetAndRenderLease>(std::move(targets),std::move(render),std::move(gamma)));
}
std::size_t DekoDevice::OutstandingStateLeases()const{return impl_->state.Outstanding();}
void DekoDevice::CompleteNativeInitializationWork(){
    diagnostic::Operation trace("B.complete_initialization_GPU_work");
    auto& v=*impl_;
    if(!v.Healthy())throw Unsupported("initialization completion on lost queue");
    if(v.primary_readback || v.presentation_readback)throw Unsupported("initialization completion with pending readback");
    // Init can end with closed offscreen scenes, without D3D Present. Execute
    // their commands before taking a quiescent state lease for the diagnostic
    // overlay. Never discard uploads or count a loading image as a map frame.
    v.FlushRecording(BatchWaitCause::Initialization);
    if(v.image_slot>=0){
        NvMultiFence fence{};
        const auto result=nwindowCancelBuffer(&v.window.NativeWindow(),v.image_slot,&fence);
        if(result)throw Unsupported("initialization acquired image cancellation failed");
        v.image_slot=-1;v.frame.Abort();v.state.Frame(false);
    }
}
}
