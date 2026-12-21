// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "native_batch_wait_profile.hpp"
#include "platform_3g.hpp"
#include "native_graphics.hpp"
#include "native_map_queries.hpp"
#include "native_frame_scope.hpp"
#include "native_texture.hpp"
#include "skin_callbacks.hpp"
#include "native_cursor.hpp"
#include "native_debug_font.hpp"
#include "native_text.hpp"
#include "native_surfaces.hpp"
#include "native_stored_state.hpp"
#include "native_form_backend.hpp"
#include "campaign_frame_layout.hpp"
#include <array>
#include <functional>
struct NWindow;
namespace srhd_awa::matrixgame::platform3g {
// Explicit VI display/layer/window lifetime for standalone native applications.
// It must outlive SwitchWindow and every presentation resource borrowing it.
class SwitchDisplay final {
public:
    SwitchDisplay();
    ~SwitchDisplay();
    SwitchDisplay(const SwitchDisplay&)=delete;
    NWindow& NativeWindow()const noexcept;
private:
    friend class DekoDevice;
    struct Impl;std::unique_ptr<Impl> impl_;
};
// Borrow a real libnx window. No HWND, Win32 message dispatch, or owned close.
class SwitchWindow final:public Window,public native_cursor::Provider,public native_form::WindowOperations {
public:
    explicit SwitchWindow(NWindow&,bool owner_visible);
    SwitchWindow(NWindow&,bool owner_visible,SwitchDisplay* display);
    ~SwitchWindow();
    SwitchWindow(const SwitchWindow&)=delete;
    void* Identity()const noexcept override;
    WindowRect ReadClientRect()override;
    WindowRect ReadWindowRect()override;
    void ResizeOuter(std::int32_t,std::int32_t)override;
    void SetFullscreenStyle()override;
    void MoveFullscreen(std::int32_t,std::int32_t)override;
    std::unique_ptr<WindowAttachment> AttachNative()override;
    std::unique_ptr<WindowAttachment> Attach(MessageHandler)override;
    void Show(Visibility)override;
    void Update()override;
    void WaitForDrawable();
    void WarpInputCursor(int,int);
    bool SampleRobotAimForDisplay(int& x,int& y)override;
    void CancelHeldInput();
    void SetWaitCheckpoint(std::function<void()>);
    bool Drawable()const noexcept;
    std::uint32_t LastVisibilityRestoreResult()const noexcept;
    CursorHandle ExchangeCursor(CursorHandle)override;
    CursorHandle ReadCursor()override;
    void DestroyCursorIcon(IconHandle)override;
    native_cursor::Store& CursorStore()override;
    void ClientPointToScreen(Base::CPoint&)override;
    void ClipCursorToWindow()override;
    void ReleaseCursor()override;
    std::intptr_t DefaultMessage(std::uint32_t,std::uintptr_t,std::intptr_t)override;
    NWindow& NativeWindow()const noexcept{return window_;}
private:
    friend class DekoDevice;
    void BindGeometry(void*,std::function<void(std::int32_t,std::int32_t)>);
    void UnbindGeometry(void*)noexcept;
    struct LifecycleImpl;NWindow& window_;SwitchDisplay* display_;std::unique_ptr<LifecycleImpl> lifecycle_;
};
// Real device and compiled material pair. Full native Init/present remains a
// separate gate from texture-cascade capability negotiation.
class DekoDevice final:public Device,public NativeGraphics,public NativeDrawSink,public native_texture::Provider,public debug_font::native::Provider,public text_backend::native::Provider,public NativeMapQueries,public NativeFrameProvider,public NativeFrameRollback,public native_surfaces::Provider,public NativeStoredStateBackend,public native_form::ScreenshotProvider {
public:
    using NativeStoredStateBackend::SetRenderState;
    using NativeStoredStateBackend::SetSamplerState;
    explicit DekoDevice(SwitchWindow&,std::uint32_t texture_arena_bytes=64*1024*1024);
    ~DekoDevice();
    DekoDevice(const DekoDevice&)=delete;
    DeviceCaps ReadCaps()override;
    CreationParameters ReadCreationParameters()override;
    DisplayMode ReadAdapterDisplayMode(std::uint32_t)override;
    DeviceResult CheckMultisample(std::uint32_t,std::uint32_t,PixelFormat,bool,std::uint32_t)override;
    DeviceResult ResetPresentation(Presentation&)override;
    GammaRamp ReadGamma(std::uint32_t)override;
    void ApplyCalibratedGamma(std::uint32_t,const GammaRamp&)override;
    void RestoreGamma(std::uint32_t,const GammaRamp&)noexcept override;
    std::uint64_t AvailableTextureBytes()override;
    std::unique_ptr<DeviceStateLease> CaptureState()override;
    std::size_t OutstandingStateLeases()const override;
    void CompleteNativeInitializationWork();
    std::shared_ptr<native_surfaces::Session> SurfaceSession()override;
    std::shared_ptr<native_texture::Session> TextureSession()override;
    std::shared_ptr<debug_font::native::Session> DebugFontSession()override;
    std::span<const std::byte> TextFontAsset(unsigned)override;
    WindowRect DrawableExtent()const noexcept;
    DeviceResult SetTextureStageState(std::uint32_t,TextureStageRegister,std::uint32_t)override;
    std::uint32_t ReadTextureStageState(std::uint32_t,TextureStageRegister)override;
    DeviceResult SetTextureMatrix(std::uint32_t,const WorldMatrix&)override;
    DeviceResult SetWorldTransform(const WorldMatrix&)override;
    WorldMatrix ReadWorldTransform()override;
    DeviceResult SetFixedVertexLayout(std::uint32_t)override;
    DeviceResult SetVideoViewport(const VideoViewport&)override;
    VideoViewport NativeReadViewport()const override;
    DeviceResult NativeCooperativeLevel()const override;
    std::uint32_t NativeRasterCaps()const override;
    std::uint32_t NativeStencilCaps()const override;
    DeviceResult NativeClear(std::span<const ClearRectangle>,std::uint32_t,std::uint32_t,float,std::uint32_t)override;
    DeviceResult NativeBeginScene()override;
    DeviceResult NativeEndScene()override;
    DeviceResult NativePresent()override;
    DeviceResult SetVideoMaterial(const VideoMaterial&)override;
    DeviceResult SetVideoLight(std::uint32_t,const VideoLight&)override;
    DeviceResult EnableVideoLight(std::uint32_t,bool)override;
    DeviceResult SetSamplerState(std::uint32_t,SamplerRegister,std::uint32_t)override;
    std::uint32_t ReadSamplerState(std::uint32_t,SamplerRegister)override;
    DeviceResult SetRenderState(RasterRegister,std::uint32_t)override;
    std::uint32_t ReadRenderState(RasterRegister)override;
    DeviceResult ClearTexture(std::uint32_t)override;
    bool TextureBound(std::uint32_t)override;
    DeviceResult BindBorrowedTexture(std::uint32_t,void*)override;
    DeviceResult BindStagingVertex(std::uint32_t,buffers::VertexBuffer*,std::uint32_t,std::uint32_t)override;
    DeviceResult BindStagingIndex(buffers::IndexBuffer*)override;
    DeviceResult NativeTransform(std::uint32_t,const WorldMatrix&)override;
    DeviceResult NativeDraw(std::uint32_t,std::uint32_t,std::uint32_t)override;
    DeviceResult NativeDrawUP(std::uint32_t,std::uint32_t,std::span<const std::byte>,std::uint32_t)override;
    DeviceResult NativeDrawIndexed(std::uint32_t,int,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t)override;
    void SetVertexLayout(std::uint32_t)override;
    void Emit(const MeshRange&)override;
    // Bind the real primary drawable; original form owns all clear operations.
    void AcquireNativeFrame();
    bool HasNativeFrame()const noexcept;
    std::span<std::uint32_t> PrepareCampaignInput(std::size_t words);
    std::span<std::uint32_t> PrepareCampaignOutput(std::size_t words);
    void DispatchCampaignPlanet(std::span<const std::uint32_t>,unsigned pairs,unsigned height);
    void DispatchCampaignAlpha(std::span<const std::uint32_t>,unsigned pairs,unsigned height);
    void DispatchCampaignSprites(std::span<const std::uint32_t>,unsigned pairs,unsigned height);
    void* AllocateCampaignFrame(const void* owner,int width,int height,int pitch);
    bool ReleaseCampaignFrame(const void* owner,const void* pixels) noexcept;
    bool MatchesCampaignFrame(const void* pixels,int width,int height,int pitch) const noexcept;
    void DispatchCampaignFrame(CampaignComputeProgram,std::span<const std::uint32_t>,const void* pixels,int width,int height,const CampaignFrameLayout&);
    bool PrepareLoadingProgress();
    void BeginNativeFrame(std::uint32_t clear_argb);
    void BeginNativeCanvasFrame(void* texture,std::span<const std::byte> pixels,int pitch,std::uint32_t clear_argb);
    void PresentNativeFrame();
    // Diagnostic A/B for draw-count drains. Other completion paths keep their
    // explicit flush and every drain still waits for completion.
    void SetDrawDrainSdkFlush(bool enabled)noexcept;
    std::uint64_t ExchangeOptimizationMask(std::uint64_t mask)noexcept;
    std::uint64_t OptimizationMask()const noexcept;
    DeviceResult AbortNativeFrame()noexcept override;
    enum class BlockKind : unsigned {Draw,CommandSpill,CommandFixed,Count};
    static constexpr std::array<unsigned,5> BlockBucketLimits{16*1024,32*1024,64*1024,256*1024,1024*1024};
    struct BlockBucket {
        std::uint64_t requests{},requested_bytes{},reserved_bytes{},hits{},miss_no_fit{},miss_above_reuse_limit{},miss_over_pool_budget{};
        ProfileTotals create;
    };
    struct DiagnosticCounters {
        std::uint64_t buffer_allocations{},buffer_bytes_total{},recorded_draws{},queue_submissions{},presents{},session_uploads{};
        std::uint64_t batch_drains{},batch_explicit_flush_calls{},max_live_draw_packets{},max_live_draw_bytes{};
        std::uint64_t upload_arena_fills{},upload_arena_fallbacks{};
        std::uint64_t deferred_submissions{},draw_l2_invalidations{},fragment_uniform_reuses{},geometry_reuses{},arena_slice_bytes{},early_submissions{};
        std::uint64_t geometry_validations_reused{};
        std::uint64_t decoded_geometry_hits{}, decoded_geometry_hit_bytes{};
        std::uint64_t resident_geometry_hits{},resident_geometry_draws{};
        std::uint64_t uniform_slices_omitted{},geometry_bind_reuses{},gamma_packet_reuses{};
        std::uint64_t image_slices_omitted{},fragment_only_uploads{},upload_free_draws{};
        std::uint64_t single_texture_draws{},unsampled_textures_omitted{},identity_gamma_frames{};
        std::uint64_t extended_material_draws{};
        std::uint64_t packed_vertex_bytes_saved{},shader_invalidations_omitted{},descriptor_invalidations_omitted{};
        std::uint64_t short_vertex_uploads{};
        std::uint64_t fused_index_draws{},fused_index_elements{};
        std::uint64_t early_after_drain{};
        std::uint64_t primary_target_fast_hits{};
        std::uint64_t indexed_vertex_defaults_omitted{};
        std::uint64_t cached_draw_rule_checks{};
        std::uint64_t small_resident_hits{},small_resident_draws{};
        std::uint64_t decoded_vertex_range_hits{},decoded_vertex_range_hit_bytes{};
        std::uint64_t vertex_layout_reuses{},viewport_reuses{},scissor_reuses{},multisample_reuses{},sampler_descriptor_reuses{},sampler_set_reuses{},sampler_slices_omitted{},sampler_bind_reuses{},image_descriptor_reuses{},image_set_reuses{},image_bind_reuses{},material_binding_reuses{},raster_reuses{},color_reuses{},line_reuses{},depth_reuses{};
        std::uint64_t color_commands_omitted{},sampler_key_slots_omitted{};
        std::uint64_t block_pool_hits{},block_pool_misses{},block_pool_bytes{},texture_pressure_events{};
        std::uint64_t block_pool_larger_hits{},upload_requested_bytes{},upload_reserved_bytes{};
        ProfileTotals draw_cpu,vertex_decode,block_create,residency,command_encode,batch_wait,state_validation;
        std::array<std::array<BlockBucket,BlockBucketLimits.size()+1>,unsigned(BlockKind::Count)> blocks{};
        ProfileTotals batch_gpu_wait,deferred_gpu_wait,present_gpu_wait,abort_gpu_wait,acquire_gpu_wait;
        ProfileTotals reset_gpu_wait,gamma_readback_gpu_wait,screenshot_gpu_wait;
        std::array<BatchWaitProfile,BatchWaitNames.size()> batch_wait_by_cause{};
        std::uint64_t max_pool_bytes{},max_pool_blocks{};
        std::uint32_t command_backing_limit{},queue_command_bytes{},queue_flush_threshold{};
        std::uint64_t texture_capacity{},texture_free{};
        std::uint64_t sdk_warnings{};
        bool queue_healthy{};
    };
    DiagnosticCounters Diagnostics()const noexcept;
    using PrimaryReadback=std::function<void(std::span<const std::byte>,unsigned,unsigned)>;
    void RequestPrimaryReadback(PrimaryReadback);
    native_form::ScreenshotPixels CaptureScreenshot()override;
    // Diagnostic view of the final swapchain image, after the display LUT.
    void RequestPresentationReadback(PrimaryReadback);
private:
    void ClearNativeFrame(std::uint32_t clear_argb);
    NativeStateStore& StoredStates()override;
    struct Impl;std::unique_ptr<Impl> impl_;
};
}
