#pragma once

#include "input_platform.hpp"
#if __has_include(<SDL2/SDL.h>)
#include <SDL2/SDL.h>
#else
#include <SDL.h>
#endif
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <iterator>
#include <optional>
#include <string>

namespace srhd_awa::platform::hostview_sdl {
inline bool Enabled() { return std::getenv("SRHD_HOSTVIEW_INTERACTIVE") != nullptr; }
inline bool PresentationEnabled() {
  return Enabled() || std::getenv("SRHD_HOSTVIEW_PRESENTATION") != nullptr;
}

inline int PresentationLimit() {
  static const int limit = [] {
    const auto* cap = std::getenv("SRHD_HOSTVIEW_FPS_LIMIT");
    const int value = cap ? std::atoi(cap) : 0;
    return value > 0 ? value : 0;
  }();
  return limit;
}

inline SDL_Rect Viewport(int width, int height, int game_width = 1280, int game_height = 720) {
  const auto content_width = std::min(width, height * game_width / game_height);
  const auto content_height = std::min(height, width * game_height / game_width);
  return {(width - content_width) / 2, (height - content_height) / 2,
          content_width, content_height};
}

class Presenter {
 public:
  bool Present(SDL_Window* window, const void* pixels, int pitch, int width, int height) {
    using namespace std::chrono;
    ++submitted;
    const int limit = PresentationLimit();
    const auto now = steady_clock::now();
    if (limit > 0 && last_present_.time_since_epoch().count() &&
        now - last_present_ < microseconds(1'000'000 / limit)) return true;
    if (!renderer_) renderer_ = SDL_CreateRenderer(window, -1, 0);
    if (!renderer_) return false;
    if (!texture_ || width != width_ || height != height_) {
      if (texture_) SDL_DestroyTexture(texture_);
      texture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGB565,
                                   SDL_TEXTUREACCESS_STREAMING, width, height);
      width_ = width;
      height_ = height;
    }
    int output_width{}, output_height{};
    if (!texture_ || SDL_UpdateTexture(texture_, nullptr, pixels, pitch) != 0 ||
        SDL_GetRendererOutputSize(renderer_, &output_width, &output_height) != 0) return false;
    const auto viewport = Viewport(output_width, output_height, width, height);
    if (viewport.w <= 0 || viewport.h <= 0) return true;
    if (SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255) != 0 || SDL_RenderClear(renderer_) != 0 ||
        SDL_RenderCopy(renderer_, texture_, nullptr, &viewport) != 0) return false;
    SDL_RenderPresent(renderer_);
    const auto completed = steady_clock::now();
    if (last_present_.time_since_epoch().count())
      interval_us = duration_cast<microseconds>(completed - last_present_).count();
    else first_present_ = completed;
    last_present_ = completed;
    ++presentations;
    return true;
  }

  std::int64_t interval_us{};
  std::uint64_t submitted{};
  std::uint64_t presentations{};

  void Close() {
    if (const auto* path = std::getenv("SRHD_HOSTVIEW_PRESENTATION_STATS")) {
      if (auto* output = std::fopen(path, "w")) {
        const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(
            last_present_ - first_present_).count();
        const auto* driver = SDL_GetCurrentVideoDriver();
        std::fprintf(output, "%d %llu %llu %lld %s\n", PresentationLimit(),
            static_cast<unsigned long long>(submitted),
            static_cast<unsigned long long>(presentations),
            static_cast<long long>(elapsed_us), driver ? driver : "unknown");
        std::fclose(output);
      }
    }
    if (texture_) SDL_DestroyTexture(texture_);
    if (renderer_) SDL_DestroyRenderer(renderer_);
    texture_ = nullptr;
    renderer_ = nullptr;
  }

 private:
  SDL_Renderer* renderer_{};
  SDL_Texture* texture_{};
  int width_{}, height_{};
  std::chrono::steady_clock::time_point first_present_;
  std::chrono::steady_clock::time_point last_present_;
};

inline Presenter presenter;

class Input {
 public:
  explicit Input(int game_width = 1280, int game_height = 720)
      : game_width_(game_width), game_height_(game_height) {}

  void RequireNeutral() {
    touch_ = false;
    touch_edges_.clear();
    neutral_required_ = true;
  }

  void Event(const SDL_Event& event) {
    if (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
      RequireNeutral();
    }
    if (event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_F11 && !event.key.repeat) {
      if (auto* window = SDL_GetWindowFromID(event.key.windowID))
        SDL_SetWindowFullscreen(window, SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN
                                           ? 0u : SDL_WINDOW_FULLSCREEN_DESKTOP);
    }
    if (event.type == SDL_MOUSEBUTTONUP && event.button.button == SDL_BUTTON_LEFT && touch_) {
      touch_ = false;
      QueueTouch(std::nullopt);
    }
    if (event.type == SDL_MOUSEBUTTONDOWN && event.button.button == SDL_BUTTON_LEFT) {
      touch_ = false;
      input_platform::RawInput probe;
      touch_ = TouchAt(SDL_GetWindowFromID(event.button.windowID), event.button.x, event.button.y, probe);
      if (touch_) QueueTouch(SDL_Point{probe.touch_x, probe.touch_y});
    }
  }

  input_platform::RawInput Read() {
    if (const auto* reset = std::getenv("SRHD_HOSTVIEW_RESET"); reset && std::remove(reset) == 0) {
      RequireNeutral();
    }
    RefreshController();
    auto* window = SDL_GetKeyboardFocus();
    if (!window) {
      RequireNeutral();
      return {};
    }
    const auto* state = SDL_GetKeyboardState(nullptr);
    auto raw = SampleButtons([state](SDL_Scancode code) { return state[code]; });
    int x{}, y{};
    const auto mouse = SDL_GetMouseState(&x, &y);
    if (touch_ && (mouse & SDL_BUTTON_LMASK)) {
      // An active drag reaches the framebuffer edge even when the mouse leaves it.
      TouchAt(window, x, y, raw, true);
    }
    if (!touch_edges_.empty()) {
      const auto edge = touch_edges_.front();
      touch_edges_.pop_front();
      raw.touch = edge.has_value();
      if (edge) {
        raw.touch_x = edge->x;
        raw.touch_y = edge->y;
      }
    }
    const bool sticks_displaced = std::abs(raw.stick_x) > 5500 || std::abs(raw.stick_y) > 5500 ||
        std::abs(raw.right_stick_x) > 5500 || std::abs(raw.right_stick_y) > 5500;
    return Filter(raw, (mouse & SDL_BUTTON_LMASK) != 0, sticks_displaced);
  }

  template<class KeyState, class SticksDisplaced>
  input_platform::RawInput ReadPhysical(bool active, KeyState key, SticksDisplaced displaced) {
    RefreshController();
    if (!active) {
      RequireNeutral();
      return {};
    }
    const auto raw = SampleButtons(key);
    return Filter(raw, false, neutral_required_ && displaced(raw));
  }

  bool ControllerConnected() const {
    return controller_ && SDL_GameControllerGetAttached(controller_);
  }

  void Close() {
    if (controller_) SDL_GameControllerClose(controller_);
    controller_ = nullptr;
    touch_ = false;
    touch_edges_.clear();
  }

 private:
  void RefreshController() {
    if (controller_ && !SDL_GameControllerGetAttached(controller_)) {
      Close();
      neutral_required_ = true;
    }
    if (!controller_) {
      for (int device = 0; device < SDL_NumJoysticks() && !controller_; ++device)
        if (SDL_IsGameController(device)) controller_ = SDL_GameControllerOpen(device);
      if (controller_) RequireNeutral();
    }
  }

  template<class KeyState>
  input_platform::RawInput SampleButtons(KeyState key) const {
    input_platform::RawInput raw;
    const auto pressed = [this](SDL_GameControllerButton button) {
      return controller_ && SDL_GameControllerGetButton(controller_, button);
    };
    const auto axis = [this](SDL_GameControllerAxis value) {
      return controller_ ? std::max<int>(-32767, SDL_GameControllerGetAxis(controller_, value)) : 0;
    };
    // SDL labels describe positions. Switch A is east and Switch B is south.
    // The game applies its own confirm/cancel setting after this translation.
    raw.a = key(SDL_SCANCODE_RETURN) || pressed(SDL_CONTROLLER_BUTTON_B);
    raw.b = key(SDL_SCANCODE_ESCAPE) || pressed(SDL_CONTROLLER_BUTTON_A);
    raw.x = key(SDL_SCANCODE_X) || pressed(SDL_CONTROLLER_BUTTON_Y);
    raw.y = key(SDL_SCANCODE_Y) || pressed(SDL_CONTROLLER_BUTTON_X);
    raw.l = key(SDL_SCANCODE_Q) || pressed(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
    raw.r = key(SDL_SCANCODE_E) || pressed(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
    raw.zl = key(SDL_SCANCODE_Z) || axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 16000;
    raw.zr = key(SDL_SCANCODE_C) || axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16000;
    raw.plus = key(SDL_SCANCODE_P) || pressed(SDL_CONTROLLER_BUTTON_START);
    raw.minus = key(SDL_SCANCODE_M) || pressed(SDL_CONTROLLER_BUTTON_BACK);
    raw.l3 = key(SDL_SCANCODE_F2) || pressed(SDL_CONTROLLER_BUTTON_LEFTSTICK);
    raw.r3 = key(SDL_SCANCODE_F3) || pressed(SDL_CONTROLLER_BUTTON_RIGHTSTICK);
    raw.dpad_up = key(SDL_SCANCODE_UP) || pressed(SDL_CONTROLLER_BUTTON_DPAD_UP);
    raw.dpad_down = key(SDL_SCANCODE_DOWN) || pressed(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    raw.dpad_left = key(SDL_SCANCODE_LEFT) || pressed(SDL_CONTROLLER_BUTTON_DPAD_LEFT);
    raw.dpad_right = key(SDL_SCANCODE_RIGHT) || pressed(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
    raw.stick_x = key(SDL_SCANCODE_D) ? 32767 : key(SDL_SCANCODE_A) ? -32767 : axis(SDL_CONTROLLER_AXIS_LEFTX);
    raw.stick_y = key(SDL_SCANCODE_W) ? 32767 : key(SDL_SCANCODE_S) ? -32767 : -axis(SDL_CONTROLLER_AXIS_LEFTY);
    raw.right_stick_x = axis(SDL_CONTROLLER_AXIS_RIGHTX);
    raw.right_stick_y = -axis(SDL_CONTROLLER_AXIS_RIGHTY);
    return raw;
  }

  input_platform::RawInput Filter(const input_platform::RawInput& raw, bool mouse_held, bool sticks_displaced) {
    if (neutral_required_) {
      neutral_required_ = raw.a || raw.b || raw.x || raw.y || raw.l || raw.r || raw.zl || raw.zr ||
          raw.l3 || raw.r3 || raw.plus || raw.minus || raw.dpad_up || raw.dpad_down ||
          raw.dpad_left || raw.dpad_right || raw.touch || mouse_held || sticks_displaced;
      return {};
    }
    return raw;
  }

  void QueueTouch(std::optional<SDL_Point> point) {
    if (touch_edges_.size() == 32) {
      touch_edges_.clear();
      touch_ = false;
      neutral_required_ = true;
      return;
    }
    touch_edges_.push_back(point);
  }

  bool TouchAt(SDL_Window* window, int x, int y, input_platform::RawInput& raw, bool clamp = false) const {
    if (!window) return false;
    int width{}, height{};
    SDL_GetWindowSize(window, &width, &height);
    const auto view = Viewport(width, height, game_width_, game_height_);
    if (view.w <= 0 || view.h <= 0) return false;
    const SDL_Point point{x, y};
    if (!clamp && !SDL_PointInRect(&point, &view)) return false;
    raw.touch = true;
    raw.touch_x = std::clamp(x - view.x, 0, view.w - 1) * game_width_ / view.w;
    raw.touch_y = std::clamp(y - view.y, 0, view.h - 1) * game_height_ / view.h;
    return true;
  }

  SDL_GameController* controller_{};
  int game_width_, game_height_;
  bool touch_{}, neutral_required_{true};
  std::deque<std::optional<SDL_Point>> touch_edges_;
};

inline Input input;

inline unsigned ButtonMask(const input_platform::RawInput& raw) {
  return unsigned(raw.a) | (raw.b << 1) | (raw.dpad_up << 2) | (raw.dpad_down << 3) |
      (raw.dpad_left << 4) | (raw.dpad_right << 5) | (raw.r3 << 6) | (raw.l3 << 7) |
      (raw.x << 8) | (raw.plus << 9) | (raw.l << 11) | (raw.r << 12) | (raw.y << 13) |
      (raw.minus << 14) | (raw.zr << 16) | (raw.zl << 17);
}

inline void Record(const input_platform::RawInput& raw) {
  const auto* path = std::getenv("SRHD_HOSTVIEW_RECORD_RAW");
  if (!path) return;
  static unsigned long long generation{};
  static unsigned events{};
  static bool have_previous{};
  static int previous[7]{};
  unsigned long long requested = 1;
  if (const auto* gate = std::getenv("SRHD_HOSTVIEW_RECORD_GATE")) {
    requested = 0;
    auto* enabled = std::fopen(gate, "r");
    if (enabled) {
      if (std::fscanf(enabled, "%llu", &requested) != 1) requested = 0;
      std::fclose(enabled);
    }
    if (generation && requested != generation) {
      const auto finished = std::string(path) + "." + std::to_string(generation) + ".closed";
      if (auto* marker = std::fopen(finished.c_str(), "w")) std::fclose(marker);
    }
  }
  if (requested != generation) {
    generation = requested;
    events = 0;
    have_previous = false;
  }
  if (!generation || events >= 120000) return;
  const auto destination = std::getenv("SRHD_HOSTVIEW_RECORD_GATE")
      ? std::string(path) + "." + std::to_string(generation) : std::string(path);
  const auto buttons = ButtonMask(raw);
  const int state[]{static_cast<int>(buttons), raw.stick_x, raw.stick_y,
                    raw.right_stick_x, raw.right_stick_y,
                    raw.touch ? raw.touch_x : -1, raw.touch ? raw.touch_y : -1};
  if (have_previous && std::equal(std::begin(state), std::end(state), std::begin(previous))) return;
  using namespace std::chrono;
  const auto ms = duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
  if (auto* file = std::fopen(destination.c_str(), "a")) {
    std::fprintf(file, "%lld %d %d %d %d %d %d %d\n", static_cast<long long>(ms), state[0],
                 state[1], state[2], state[3], state[4], state[5], state[6]);
    std::fclose(file);
    std::copy(std::begin(state), std::end(state), std::begin(previous));
    have_previous = true;
    if (++events == 120000) {
      if (auto* marker = std::fopen((destination + ".limit").c_str(), "w")) std::fclose(marker);
    }
  }
}

inline void PublishStatus(const input_platform::RawInput& raw) {
  const auto* path = std::getenv("SRHD_HOSTVIEW_STATUS");
  if (!path) return;
  using namespace std::chrono;
  static steady_clock::time_point last;
  const auto now = steady_clock::now();
  if (now - last < milliseconds(200)) return;
  last = now;
  const auto temporary = std::string(path) + ".tmp";
  if (auto* file = std::fopen(temporary.c_str(), "w")) {
    const bool written = std::fprintf(file, "%u %d %d %d %d %d %d %llu %lld\n",
        ButtonMask(raw), raw.stick_x, raw.stick_y, raw.right_stick_x, raw.right_stick_y,
        raw.touch ? raw.touch_x : -1, raw.touch ? raw.touch_y : -1,
        static_cast<unsigned long long>(presenter.presentations),
        static_cast<long long>(presenter.interval_us)) > 0;
    if (std::fclose(file) == 0 && written) {
      std::error_code error;
      std::filesystem::rename(temporary, path, error);
    }
  }
}
}  // namespace srhd_awa::platform::hostview_sdl
