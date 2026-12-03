#include "hostview_sdl.hpp"
#include "../../../port/matrixgame/native-engine/native_stick_policy.hpp"

#include <array>
#include <cassert>
#include <filesystem>
#include <fstream>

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
  const auto battle_view = Viewport(1280, 720, 1024, 768);
  assert(battle_view.x == 160 && battle_view.y == 0 &&
         battle_view.w == 960 && battle_view.h == 720);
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
  Input external(1024, 768);
  const auto no_keys = [](SDL_Scancode) { return false; };
  const auto displaced = [](const auto& value) {
    using namespace srhd_awa::matrixgame::native_input;
    return srhd_awa::platform::stick_axis::OutsideDeadzone(value.stick_x, value.stick_y, PointerDeadzone) ||
           RobotAimDisplaced({value.right_stick_x, value.right_stick_y});
  };
  const auto read_physical = [&](bool active = true) { return external.ReadPhysical(active, no_keys, displaced); };
  assert(ButtonMask(read_physical()) == 0);
  button(SDL_CONTROLLER_BUTTON_A, 0);
  button(SDL_CONTROLLER_BUTTON_Y, 0);
  assert(ButtonMask(read_physical()) == 0);
  button(SDL_CONTROLLER_BUTTON_B, 1);
  assert(read_physical().a);
  assert(ButtonMask(read_physical(false)) == 0);
  assert(ButtonMask(read_physical()) == 0);
  assert(SDL_JoystickDetachVirtual(index) == 0);
  assert(ButtonMask(adapter.Read()) == 0);
  assert(ButtonMask(read_physical()) == 0 && !external.ControllerConnected());
  SDL_JoystickClose(joystick);

  const auto new_index = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER,
                                                  SDL_CONTROLLER_AXIS_MAX, SDL_CONTROLLER_BUTTON_MAX, 0);
  assert(new_index >= 0);
  joystick = SDL_JoystickOpen(new_index);
  assert(joystick);
  axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT, -32768);
  axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 32767);
  axis(SDL_CONTROLLER_AXIS_RIGHTX, 3000);
  axis(SDL_CONTROLLER_AXIS_RIGHTY, 3000);
  assert(!read_physical().zr && external.ControllerConnected());
  axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, -32768);
  assert(read_physical().right_stick_x == 0);
  assert(read_physical().right_stick_y == 0); // Diagonal aim remains blocked after reconnect.
  axis(SDL_CONTROLLER_AXIS_RIGHTX, 0);
  axis(SDL_CONTROLLER_AXIS_RIGHTY, 0);
  assert(read_physical().right_stick_x == 0);
  axis(SDL_CONTROLLER_AXIS_RIGHTX, 4500);
  const auto reconnected = read_physical();
  assert(reconnected.right_stick_x == 4500);
  axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 32767);
  assert(read_physical().zr);
  assert(SDL_JoystickDetachVirtual(new_index) == 0);
  assert(!read_physical().zr && !external.ControllerConnected());
  external.Close();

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
  click.button.type = SDL_MOUSEBUTTONDOWN;
  adapter.Event(click);
  SDL_Event lost{};
  lost.window.type = SDL_WINDOWEVENT;
  lost.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
  lost.window.windowID = SDL_GetWindowID(window);
  adapter.Event(lost);
  assert(!adapter.Read().touch); // Pending touches from the old focus are discarded.
  SDL_Event fullscreen{};
  fullscreen.key.type = SDL_KEYDOWN;
  fullscreen.key.keysym.sym = SDLK_F11;
  fullscreen.key.windowID = SDL_GetWindowID(window);
  adapter.Event(fullscreen);
  assert(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);
  adapter.Event(fullscreen);
  assert(!(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN));
  adapter.Close();
  SDL_JoystickClose(joystick);

  const auto recording_dir = std::filesystem::temp_directory_path() /
      ("hostview-recording-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  assert(std::filesystem::create_directory(recording_dir));
  const auto gate = recording_dir / "gate";
  const auto prefix = recording_dir / "input.txt";
  assert(SDL_setenv("SRHD_HOSTVIEW_RECORD_GATE", gate.c_str(), 1) == 0);
  assert(SDL_setenv("SRHD_HOSTVIEW_RECORD_RAW", prefix.c_str(), 1) == 0);
  const srhd_awa::platform::input_platform::RawInput held{.stick_x = 13000, .a = true, .right_stick_y = -5400};
  for (int generation = 1; generation <= 2; ++generation) {
    { std::ofstream file(gate); file << generation << '\n'; }
    Record(held);
    Record(held);
    assert(std::filesystem::remove(gate));
    Record(held);
    auto file = prefix.string() + "." + std::to_string(generation);
    assert(std::filesystem::is_regular_file(file + ".closed"));
    std::ifstream input(file);
    std::string sample, extra;
    assert(std::getline(input, sample) && !std::getline(input, extra));
    assert(sample.ends_with(" 1 13000 0 0 -5400 -1 -1"));
    input.close();
    assert(std::filesystem::remove(file));
    assert(std::filesystem::remove(file + ".closed"));
  }
  SDL_SetWindowSize(window, 64, 48);
  const std::array<std::uint16_t, 64 * 48> pixels{};
  const auto stats = recording_dir / "presentation.txt";
  assert(SDL_setenv("SRHD_HOSTVIEW_PRESENTATION", "1", 1) == 0);
  assert(SDL_setenv("SRHD_HOSTVIEW_PRESENTATION_STATS", stats.c_str(), 1) == 0);
  assert(PresentationEnabled());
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
  std::ifstream receipt(stats);
  int applied_limit = -1;
  unsigned long long submitted = 0, presented = 0;
  long long elapsed = 0;
  std::string driver;
  assert(receipt >> applied_limit >> submitted >> presented >> elapsed >> driver);
  assert(applied_limit == limit && presented == 2 && driver == SDL_GetCurrentVideoDriver());
  if (limit) {
    assert(submitted > presented && elapsed >= 1'000'000 / limit);
  } else {
    assert(submitted == presented);
  }
  receipt.close();
  assert(std::filesystem::remove(stats));
  assert(std::filesystem::remove(recording_dir));
  SDL_DestroyWindow(window);
  SDL_Quit();
}
