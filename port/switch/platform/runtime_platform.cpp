#include "runtime_platform.hpp"
#include "win32_compat_window.hpp"
#include "rgb565_presentation.hpp"
#include <cstdio>
#include <cstdlib>

#if defined(__SWITCH__) || defined(E2E5_HOST_SDL_WINDOW)
#include <SDL2/SDL.h>
#endif
#if defined(E2E5_HOST_SDL_WINDOW) && !defined(__SWITCH__)
#include "hostview_sdl.hpp"
#endif
#if defined(__SWITCH__)
#include <switch.h>
#endif

namespace srhd_awa::platform::runtime_platform {

bool BackgroundWindow() noexcept {
#if defined(_WIN32) && defined(E2E5_HOST_SDL_WINDOW) && !defined(__SWITCH__)
  return std::getenv("SRHD_HOSTVIEW_BACKGROUND") != nullptr;
#else
  return false;
#endif
}

bool InitializePlatformServices(State* state, std::string* error) {
  if (!state || state->services_initialized) {
    if (error) *error = "platform state is already initialized";
    return false;
  }
#if defined(__SWITCH__) || defined(E2E5_HOST_SDL_WINDOW)
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
    if (error) *error = SDL_GetError();
    return false;
  }
#endif
#if defined(__SWITCH__)
  state->timing_frequency = static_cast<std::int64_t>(armGetSystemTickFreq());
#else
  // Host probes use the monotonic clock even when an SDL window is requested.
  state->timing_frequency = 1000000000LL;
#endif
  state->services_initialized = true;
  return true;
}

bool CreateMainWindow(State* state, std::string* error) {
  if (!state || !state->services_initialized || state->window_token != 0) {
    if (error) *error = "platform services are not ready for window creation";
    return false;
  }
#if defined(__SWITCH__) || defined(E2E5_HOST_SDL_WINDOW)
#if defined(__SWITCH__)
  // A registered deko presenter already owns the real libnx NWindow. SDL's
  // Switch CreateWindow always creates an EGL surface on that same NWindow;
  // keep SDL input services but register only the logical Win32 window here.
  if (!renderer_platform::CurrentRgb565Presenter()) {
#endif
  std::uint32_t window_flags = SDL_WINDOW_SHOWN;
#if defined(_WIN32) && defined(E2E5_HOST_SDL_WINDOW) && !defined(__SWITCH__)
  const bool background_window = BackgroundWindow();
  if (background_window) window_flags = SDL_WINDOW_HIDDEN;
#endif
#if defined(E2E5_HOST_SDL_WINDOW) && !defined(__SWITCH__)
  if (hostview_sdl::Enabled()) window_flags |= SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
#endif
  SDL_Window* window = SDL_CreateWindow("Space Rangers HD: A War Apart", SDL_WINDOWPOS_CENTERED,
      SDL_WINDOWPOS_CENTERED, 1280, 720, window_flags);
  if (!window) {
    if (error) *error = SDL_GetError();
    std::fprintf(stderr,"SDL_CreateWindow failed: %s\n",SDL_GetError());
    return false;
  }
  state->native_window = window;
#if defined(_WIN32) && defined(E2E5_HOST_SDL_WINDOW) && !defined(__SWITCH__)
  if (background_window) {
    const auto flags = SDL_GetWindowFlags(window);
    std::fprintf(stderr, "HOSTVIEW_BACKGROUND_WINDOW hidden=%d focused=%d\n",
                 (flags & SDL_WINDOW_HIDDEN) != 0, (flags & SDL_WINDOW_INPUT_FOCUS) != 0);
    std::fflush(stderr);
  }
#endif
#if defined(__SWITCH__)
  }
#endif
#endif
#if defined(__SWITCH__) || defined(E2E_HOST_RESOLVER_TEST)
  state->window_token = win32_compat::RegisterMainWindow(state->native_window, 1280, 720);
#else
  state->window_token = 1; // Retained host diagnostic target has no Win32 resolver.
#endif
  if (!state->window_token) {
    if (error) *error = "synthetic Win32 window allocation failed";
    return false;
  }
  return true;
}

void PumpEvents(const State& state) {
#if defined(__SWITCH__) || defined(E2E5_HOST_SDL_WINDOW)
  if (state.native_window) SDL_PumpEvents();
#else
  (void)state;
#endif
}

void ShutdownPlatformServices(State* state) {
  if (!state) return;
#if defined(__SWITCH__) || defined(E2E_HOST_RESOLVER_TEST)
  if (state->window_token) win32_compat::UnregisterMainWindow(state->window_token);
#endif
#if defined(__SWITCH__) || defined(E2E5_HOST_SDL_WINDOW)
#if defined(E2E5_HOST_SDL_WINDOW) && !defined(__SWITCH__)
  if (hostview_sdl::Enabled()) hostview_sdl::input.Close();
#endif
  if (state->native_window) SDL_DestroyWindow(static_cast<SDL_Window*>(state->native_window));
  if (state->services_initialized) SDL_Quit();
#endif
  *state = {};
}
}  // namespace srhd_awa::platform::runtime_platform
