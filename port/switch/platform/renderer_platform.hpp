#pragma once

#include <cstdint>
#include <string>

namespace GR_GraphBuf { struct TGraphBufGR; }

namespace srhd_awa::platform::renderer_platform {

// A message loop owns its software canvas for its entire lifetime. Nested
// windows borrow a copy of the parent image; closing them restores the parent
// canvas instead of leaving their pixels in a shared framebuffer.
class SceneCanvas {
public:
  explicit SceneCanvas(bool inherit_background, const void* scene = nullptr);
  ~SceneCanvas();
  SceneCanvas(const SceneCanvas&) = delete;
  SceneCanvas& operator=(const SceneCanvas&) = delete;
  std::uint64_t NestedMillis() const { return nested_millis_; }
private:
  friend void PreserveCapturedBackground();
  friend void SceneFrameBegin(const void*,std::int64_t,std::int64_t,std::int64_t);
  friend void SceneFrameEnd(const void*);
  friend void SceneAction(const char*,const void*,std::int64_t,std::int64_t);
  friend void SceneCache(const char*,const void*,const void*,GR_GraphBuf::TGraphBufGR*,bool,bool);
  friend bool PresentRgb565(const void*,std::int32_t,std::int32_t,std::int32_t);
  const void* scene_{};
  std::uint64_t generation_{}, frames_{};
  int screen_id_{-1};
  unsigned pending_samples_{};
  bool sample_frame_{};
  std::int64_t turn_{-1}, film_{-1}, order_{-1};
  GR_GraphBuf::TGraphBufGR* parent_{};
  GR_GraphBuf::TGraphBufGR* canvas_{};
  GR_GraphBuf::TGraphBufGR* parent_aux_{};
  SceneCanvas* parent_scope_{};
  GR_GraphBuf::TGraphBufGR* captured_{};
  std::uint64_t captured_source_hash_{};
  bool captured_ready_{};
  std::uint64_t started_ms_{}, nested_millis_{};
  bool nested_{};
};

// Time spent in child message loops is paused time for the caller's arcade.
std::uint64_t NestedLoopMillis();

// Own the result of CaptureScreenBackground across the caller's OnClose/Clear.
// The next overlay may consume it only from that same scene owner.
void PreserveCapturedBackground();
// Observation only; disabled unless scene-mode.txt contains on.
void SceneFrameBegin(const void* scene,std::int64_t turn=-1,
                     std::int64_t film=-1,std::int64_t order=-1);
void SceneFrameEnd(const void* scene);
void SceneAction(const char* event,const void* scene,std::int64_t turn,std::int64_t value);
void SceneCache(const char* event,const void* scene,const void* control,
                GR_GraphBuf::TGraphBufGR* buffer,bool alpha,bool borrowed);

struct RendererConfig {
  std::int32_t game_width{1280};
  std::int32_t game_height{720};
  std::int32_t presentation_width{1280};
  std::int32_t presentation_height{720};
  std::int32_t minimap_buffer_size{156};
  bool vsync{};
  bool scale_viewport{true};
  bool frame_limit{true};
};

struct PresentationDiagnostics {
  bool renderer_ready{};
  bool texture_ready{};
  bool present_succeeded{};
  std::int32_t output_width{};
  std::int32_t output_height{};
  std::int32_t destination_x{};
  std::int32_t destination_y{};
  std::int32_t destination_width{};
  std::int32_t destination_height{};
};

void SetNativeWindow(void* native_window);
#if defined(_WIN32) && defined(E2E5_HOST_SDL_WINDOW)
void* NativeWindow();
#endif
bool InitializeSoftwareRenderer(const RendererConfig& config, std::string* error);
bool InitializeReleaseCompatibleDefaults(std::string* error);
bool ApplyVSyncSetting(bool enabled);
void ShutdownPresentation();
// Release the E2E516 SDL texture/renderer while retaining the game canvas and
// window. The renderer is recreated lazily on the first post-battle frame.
// The caller must first stop the native owner before Resume.
void SuspendSdlPresentationForBattle();
void ResumeSdlPresentationAfterBattle();
void ShutdownSoftwareRenderer();
bool PresentRgb565(const void* pixels, std::int32_t pitch, std::int32_t width,
                   std::int32_t height);
bool IsInitialized();
std::uint64_t PresentationCount();
std::uint64_t LastPresentationHash();
PresentationDiagnostics LastPresentationDiagnostics();

}  // namespace srhd_awa::platform::renderer_platform
