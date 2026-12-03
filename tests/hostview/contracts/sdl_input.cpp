#include "hostview_sdl.hpp"

#include <array>
#include <cassert>

namespace {
SDL_Window* focus{};
}

// The dummy SDL video driver cannot give a window desktop focus. SDL still
// owns the window and the entire joystick path, including virtual device events.
extern "C" SDL_Window* __wrap_SDL_GetKeyboardFocus() {
  return focus;
}

int main() {
  using namespace srhd_awa::platform::hostview_sdl;
  assert(SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1"));
  assert(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) == 0);
  auto* window = SDL_CreateWindow("HostView input contract", 0, 0, 1280, 960, SDL_WINDOW_HIDDEN);
  assert(window);
  focus = window;
  const int index = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER,
                                             SDL_CONTROLLER_AXIS_MAX, SDL_CONTROLLER_BUTTON_MAX, 0);
  assert(index >= 0);
  auto* joystick = SDL_JoystickOpen(index);
  assert(joystick && SDL_IsGameController(index));
  assert(SDL_JoystickSetVirtualAxis(joystick, SDL_CONTROLLER_AXIS_TRIGGERLEFT, -32768) == 0);
  assert(SDL_JoystickSetVirtualAxis(joystick, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, -32768) == 0);
  SDL_JoystickUpdate();

  Input adapter;
  auto raw = adapter.Read();
  assert(ButtonMask(raw) == 0);
  const auto button = [&](SDL_GameControllerButton button_id, int state) {
    assert(SDL_JoystickSetVirtualButton(joystick, button_id, state) == 0);
    SDL_JoystickUpdate();
  };
  const auto axis = [&](SDL_GameControllerAxis axis_id, Sint16 value) {
    assert(SDL_JoystickSetVirtualAxis(joystick, axis_id, value) == 0);
    SDL_JoystickUpdate();
  };
  button(SDL_CONTROLLER_BUTTON_B, 1);
  button(SDL_CONTROLLER_BUTTON_X, 1);
  button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT, 1);
  axis(SDL_CONTROLLER_AXIS_LEFTY, -32768);
  axis(SDL_CONTROLLER_AXIS_RIGHTX, 23000);
  axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 32767);
  raw = adapter.Read();
  assert(raw.a && !raw.b && raw.y && !raw.x && raw.dpad_right && raw.zr && !raw.zl);
  assert(raw.stick_y == 32767 && raw.right_stick_x == 23000);

  focus = nullptr;
  assert(ButtonMask(adapter.Read()) == 0);
  focus = window;
  assert(ButtonMask(adapter.Read()) == 0); // Held input cannot survive focus loss.
  button(SDL_CONTROLLER_BUTTON_B, 0);
  button(SDL_CONTROLLER_BUTTON_X, 0);
  button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT, 0);
  axis(SDL_CONTROLLER_AXIS_LEFTY, 0);
  axis(SDL_CONTROLLER_AXIS_RIGHTX, 0);
  axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, -32768);
  assert(ButtonMask(adapter.Read()) == 0);
  button(SDL_CONTROLLER_BUTTON_A, 1);
  button(SDL_CONTROLLER_BUTTON_Y, 1);
  raw = adapter.Read();
  assert(raw.b && !raw.a && raw.x && !raw.y);
  assert(SDL_JoystickDetachVirtual(index) == 0);
  assert(ButtonMask(adapter.Read()) == 0);

  SDL_Event click{};
  click.button.type = SDL_MOUSEBUTTONDOWN;
  click.button.windowID = SDL_GetWindowID(window);
  click.button.button = SDL_BUTTON_LEFT;
  click.button.x = 640;
  click.button.y = 119;
  adapter.Event(click);
  assert(!adapter.Read().touch); // Top letterbox bar, excluded from game input.
  click.button.y = 480;
  adapter.Event(click);
  click.button.type = SDL_MOUSEBUTTONUP;
  adapter.Event(click);
  raw = adapter.Read();
  assert(raw.touch && raw.touch_x == 640 && raw.touch_y == 360);
  assert(!adapter.Read().touch); // Both edges are delivered even within a poll.
  adapter.Close();
  SDL_JoystickClose(joystick);

  SDL_SetWindowSize(window, 64, 48);
  const std::array<std::uint16_t, 64 * 48> pixels{};
  const auto* fps_setting = std::getenv("SRHD_HOSTVIEW_FPS_LIMIT");
  const auto limit = fps_setting ? std::atoi(fps_setting) : 0;
  Presenter frames;
  assert(frames.Present(window, pixels.data(), 64 * 2, 64, 48));
  assert(frames.presentations == 1);
  if (limit) {
    for (int attempt = 0; attempt < 250 && frames.presentations == 1; ++attempt) {
      SDL_Delay(1);
      assert(frames.Present(window, pixels.data(), 64 * 2, 64, 48));
    }
    assert(frames.interval_us >= 1'000'000 / limit);
  } else {
    assert(frames.Present(window, pixels.data(), 64 * 2, 64, 48));
    assert(frames.presentations == 2);
  }
  std::printf("SDL virtual input and RGB565 present: limit=%d interval_us=%lld\n",
              limit, static_cast<long long>(frames.interval_us));
  frames.Close();
  SDL_DestroyWindow(window);
  SDL_Quit();
}
