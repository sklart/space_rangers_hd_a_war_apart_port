#include "runtime_support.hpp"
#include "stage_log.hpp"
#include "units/GR_Main.hpp"
#include "units/Rangers.hpp"
#include "game_path.hpp"
#include "user_root.hpp"
#include "win32_compat_messages.hpp"
#include "win32_compat_window.hpp"
#include "campaign_text_entry.hpp"
#if defined(SRHD_PERFORMANCE_DIAGNOSTICS)
#include "e2e515_perf.hpp"
#endif

#include <atomic>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>

namespace {
bool HostViewKeyboard(const srhd_awa::platform::controller_text_input::Request& request,
                      std::u16string& value, void* context) {
  const auto& directory = *static_cast<const std::filesystem::path*>(context);
  static std::uint64_t sequence{};
  const auto id = ++sequence;
  const auto utf8 = std::filesystem::path(request.initial).u8string();
  const auto temporary = directory / "osk-request.tmp";
  std::ofstream output(temporary);
  output << id << ' ' << request.min_length << ' ' << request.max_length << '\n'
         << request.header << '\n';
  output.write(reinterpret_cast<const char*>(utf8.data()), utf8.size());
  output << '\n';
  output.close();
  std::error_code error;
  if (!output) return false;
  std::filesystem::rename(temporary, directory / "osk-request.txt", error);
  if (error) return false;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(5);
  while (std::chrono::steady_clock::now() < deadline) {
    std::ifstream response(directory / "osk-response.txt");
    std::uint64_t reply{};
    std::string action, text;
    if ((response >> reply >> action) && reply == id) {
      if (action != "accept") return false;
      std::getline(response, text);
      if (!std::getline(response, text) || text.size() > request.max_length * 4) return false;
      try {
        value = std::filesystem::path(std::u8string(text.begin(), text.end())).u16string();
      } catch (const std::filesystem::filesystem_error&) {
        return false;
      }
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return false;
}

bool RouteKeyboard(const srhd_awa::platform::controller_text_input::Request& request,
                   std::u16string& value, void*) {
  static unsigned calls{};
  ++calls;
  if (const auto* requested = std::getenv("E2E515_HOST_SAVE_NAME")) {
    const auto fixture = std::filesystem::u8path(requested).u16string();
    if (calls == 1) {
      value = fixture;
      srhd_awa::platform::stage_log::Log("HOST OSK save fixture call=1 result=Accept");
      return true;
    }
    srhd_awa::platform::stage_log::Log(request.initial == fixture
        ? "HOST OSK save fixture call=2 initial_matches=1 result=Cancel"
        : "FAIL HOST OSK save fixture call=2 initial_matches=0 result=Cancel");
    return false;
  }
  if (calls == 1) {
    value = u"Пилот Ёж";
    srhd_awa::platform::stage_log::Log("HOST OSK fixture call=1 result=Accept");
    return true;
  }
  if (calls == 2) {
    srhd_awa::platform::stage_log::Log(request.initial == u"Пилот Ёж"
        ? "HOST OSK fixture call=2 initial_matches=1 result=Cancel"
        : "FAIL HOST OSK fixture call=2 initial_matches=0 result=Cancel");
    return false;
  }
  if (calls == 3) {
    value = u"Проба Ёж";
    srhd_awa::platform::stage_log::Log("HOST OSK fixture call=3 result=Accept");
    return true;
  }
  if (calls == 4) {
    srhd_awa::platform::stage_log::Log(request.initial == u"Проба Ёж"
        ? "HOST OSK fixture call=4 initial_matches=1 result=Cancel"
        : "FAIL HOST OSK fixture call=4 initial_matches=0 result=Cancel");
    return false;
  }
  return false;
}

void DriveRawPadMailbox(const std::filesystem::path& stage, const std::atomic<bool>& running) {
  std::uint64_t previous{};
  while (running.load()) {
    std::ifstream file(stage / "pad-input.txt");
    std::uint64_t sequence{}, mask{};
    if ((file >> sequence >> mask) && sequence > previous && mask < (1u << 19)) {
      srhd_awa::platform::input_platform::RawInput raw{};
      raw.a = mask & 1; raw.b = mask & 2; raw.dpad_up = mask & 4; raw.dpad_down = mask & 8;
      raw.dpad_left = mask & 16; raw.dpad_right = mask & 32; raw.r3 = mask & 64;
      raw.l3 = mask & 128; raw.x = mask & 256; raw.plus = mask & 512;
      raw.l = mask & 2048; raw.r = mask & 4096;
      raw.y = mask & 8192;
      raw.minus = mask & 16384;
      raw.zr = mask & 65536;
      raw.zl = mask & 131072;
      if (mask & 1024) {
        if (!(file >> raw.touch_x >> raw.touch_y) || raw.touch_x < 0 || raw.touch_x >= 1280 ||
            raw.touch_y < 0 || raw.touch_y >= 720) {
          std::this_thread::sleep_for(std::chrono::milliseconds(20));
          continue;
        }
        raw.touch = true;
      }
      if (mask & 32768) {
        if (!(file >> raw.stick_x >> raw.stick_y) || raw.stick_x < -32767 || raw.stick_x > 32767 ||
            raw.stick_y < -32767 || raw.stick_y > 32767) {
          std::this_thread::sleep_for(std::chrono::milliseconds(20));
          continue;
        }
      }
      if (mask & (1u << 18)) {
        if (!(file >> raw.right_stick_x >> raw.right_stick_y) ||
            raw.right_stick_x < -32767 || raw.right_stick_x > 32767 ||
            raw.right_stick_y < -32767 || raw.right_stick_y > 32767) {
          std::this_thread::sleep_for(std::chrono::milliseconds(20));
          continue;
        }
      }
      const auto revision = srhd_awa::platform::win32_compat::InjectHostInputTracked(raw);
      while (running.load() && !srhd_awa::platform::win32_compat::HostInputConsumed(revision))
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      if (!running.load()) break;
      previous = sequence;
      // Host input protocol acknowledgement must not wait for the asynchronous
      // diagnostic writer: that would turn a short press into a held repeat.
      {
        const auto temporary = stage / "pad-ack.tmp";
        std::ofstream ack(temporary);
        ack << sequence << ' ' << mask << '\n';
        ack.close();
        std::error_code error;
        if (ack) std::filesystem::rename(temporary, stage / "pad-ack.txt", error);
        if (!ack || error)
          srhd_awa::platform::stage_log::Log("FAIL HOST raw pad acknowledgement");
      }
      char marker[96]{};
      std::snprintf(marker, sizeof(marker), "HOST raw pad sequence=%llu mask=%llu",
          static_cast<unsigned long long>(sequence), static_cast<unsigned long long>(mask));
      srhd_awa::platform::stage_log::Log(marker);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  srhd_awa::platform::win32_compat::InjectHostInput({});
}

void DriveMenuProbe(const std::filesystem::path& stage,
                    const std::atomic<bool>& running, char key) {
  const auto log = stage / "sdmc:/switch/space-rangers-hd-a-war-apart/logs/e2e.log";
  unsigned step = 0;
  while (running.load()) {
    std::string lines;
    try {
      std::ifstream stream(log);
      if (stream) lines.assign(std::istreambuf_iterator<char>(stream), {});
    } catch (const std::ios_base::failure&) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      continue;
    }
    const auto window = srhd_awa::platform::win32_compat::MainWindow();
    if (window && step == 0 && lines.find("screen first presented id=1 ") != std::string::npos) {
      srhd_awa::platform::stage_log::Log("HOST menu probe begin");
      srhd_awa::platform::win32_compat::PostHostKey(window, key);
      step = 1;
    }
    const auto began = lines.find("HOST menu probe begin");
    const auto panel = lines.rfind("screen dispatch id=40 postload=");
    if (key == 'A' && step == 1 && panel != std::string::npos &&
        lines.find("screen Run frames=60", panel) != std::string::npos) {
      srhd_awa::platform::win32_compat::PostHostKey(window, 0x28);
      srhd_awa::platform::win32_compat::PostHostReturnKey(window);
      step = 2;
    }
    const auto arena = lines.rfind("screen dispatch id=21 postload=");
    const bool done = key == 'M'
        ? began != std::string::npos && lines.find("screen Run OnOpen ready", began) != std::string::npos &&
          lines.find("screen Run frames=60", began) != std::string::npos
        : step == 2 && arena != std::string::npos &&
          lines.find("screen RunContinuous frames=60", arena) != std::string::npos;
    if (done) {
      srhd_awa::platform::stage_log::Log("HOST menu probe completed");
      return;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}

void DriveMenuExit(const std::filesystem::path& stage, const std::atomic<bool>& running) {
  const auto log = stage / "sdmc:/switch/space-rangers-hd-a-war-apart/logs/e2e.log";
  std::size_t confirmation_start = std::string::npos;
  while (running.load()) {
    try {
      std::ifstream stream(log);
      if (stream) {
        const std::string lines{std::istreambuf_iterator<char>(stream), {}};
        const auto window = srhd_awa::platform::win32_compat::MainWindow();
        if (window && confirmation_start == std::string::npos &&
            lines.find("screen first presented id=1 ") != std::string::npos &&
            srhd_awa::platform::win32_compat::PostHostKey(window, 0x1b)) {
          confirmation_start = lines.size();
          srhd_awa::platform::stage_log::Log("HOST main menu exit requested");
        } else if (window && confirmation_start != std::string::npos &&
                   lines.find("loop name= phase=geometry ready", confirmation_start) != std::string::npos &&
                   srhd_awa::platform::win32_compat::PostHostReturnKey(window)) {
          srhd_awa::platform::stage_log::Log("HOST main menu exit confirmed");
          return;
        }
      }
    } catch (const std::ios_base::failure&) {
      // The writer may still be opening the journal.
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}

void DriveOriginalOptions(const std::filesystem::path& stage,
                          const std::atomic<bool>& running) {
  const bool save_first = std::getenv("E2E5_HOST_OPTIONS_SAVE") != nullptr;
  const bool save_with_vsync = std::getenv("E2E5_HOST_OPTIONS_SAVE_VSYNC") != nullptr;
  const bool change_audio_volume = std::getenv("E2E5_HOST_OPTIONS_AUDIO") != nullptr;
  const bool toggle_music = std::getenv("E2E5_HOST_OPTIONS_MUSIC") != nullptr;
  const auto log = stage / "sdmc:/switch/space-rangers-hd-a-war-apart/logs/e2e.log";
  unsigned opened = 0;
  unsigned closed = 0;
  unsigned interaction_step = 0;
  while (running.load()) {
    std::string lines;
    try {
      std::ifstream stream(log);
      if (stream)
        lines.assign(std::istreambuf_iterator<char>(stream),
                     std::istreambuf_iterator<char>());
    } catch (const std::ios_base::failure&) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      continue;
    }
    const auto count = [&](const char* marker) {
      unsigned value = 0;
      for (auto at = lines.find(marker); at != std::string::npos;
           at = lines.find(marker, at + 1)) ++value;
      return value;
    };
    const auto window = srhd_awa::platform::win32_compat::MainWindow();
    const auto menu_at = lines.rfind("screen dispatch id=1 postload=");
    if (window && opened < 2 &&
        count("screen dispatch id=1 postload=") > opened &&
        menu_at != std::string::npos &&
        lines.find("screen Run OnOpen ready", menu_at) != std::string::npos &&
        srhd_awa::platform::win32_compat::PostHostKey(window, 'C')) {
      ++opened;
    }
    const auto options_at = lines.rfind("screen dispatch id=26 postload=");
    const bool options_ready = window && opened > closed &&
        count("screen dispatch id=26 postload=") > closed &&
        options_at != std::string::npos &&
        lines.find("options groups constructed", options_at) != std::string::npos &&
        lines.find("screen Run first frame attempted", options_at) != std::string::npos;
    if (options_ready) {
      const auto current = lines.substr(options_at);
      const auto click_logged_bounds = [&](const std::string& marker) {
        const auto at = current.find(marker);
        if (at == std::string::npos) return false;
        int left{}, top{}, right{}, bottom{};
        if (std::sscanf(current.c_str() + at + marker.size(),
                        "%d,%d,%d,%d", &left, &top, &right, &bottom) != 4 ||
            right <= left || bottom <= top) return false;
        return srhd_awa::platform::win32_compat::PostHostLeftClick(
            window, (left + right) / 2, (top + bottom) / 2);
      };
      const auto group = [&](unsigned index) {
        return click_logged_bounds("options group button=" +
                                   std::to_string(index) + " bounds=");
      };
      if (save_first && !save_with_vsync && closed == 0) {
        if (group(6)) ++closed;
      } else if (closed == 0) {
        if (interaction_step == 0 && group(1)) ++interaction_step;
        else if (interaction_step == 1 &&
                 current.find("options active group=1") != std::string::npos &&
                 click_logged_bounds("options choice target=VSync bounds=")) ++interaction_step;
        else if (interaction_step == 2 &&
                 current.find("options choice selected VSync=") != std::string::npos &&
                 group(2)) ++interaction_step;
        else if (interaction_step == 3 &&
                 current.find("options active group=2") != std::string::npos &&
                 change_audio_volume &&
                 click_logged_bounds("options slider target=MusicVolume bounds="))
          interaction_step = 30;
        else if (interaction_step == 30 &&
                 click_logged_bounds("options slider target=SoundVolume bounds="))
          interaction_step = 31;
        else if ((interaction_step == 3 || interaction_step == 31) && toggle_music &&
                 click_logged_bounds("options choice target=Music bounds="))
          interaction_step = 32;
        else if ((interaction_step == 3 || interaction_step == 31 || interaction_step == 32) &&
                 current.find("options active group=2") != std::string::npos &&
                 group(4)) interaction_step = 4;
        else if (interaction_step == 4 &&
                 current.find("options mode=1") != std::string::npos &&
                 group(1)) ++interaction_step;
        else if (interaction_step == 5 &&
                 current.find("options active group=5") != std::string::npos &&
                 (save_with_vsync ? group(6) :
                     srhd_awa::platform::win32_compat::PostHostKey(window, 0x1b))) {
          ++interaction_step;
          ++closed;
        }
      } else if (srhd_awa::platform::win32_compat::PostHostKey(window, 0x1b)) {
        ++closed;
        if (closed == 2) return;
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}

void DriveManualSlot(const std::filesystem::path& log, const std::atomic<bool>& running) {
  while (running.load()) {
    std::ifstream stream(log);
    const std::string lines{std::istreambuf_iterator<char>(stream), {}};
    const auto dispatch = lines.rfind("screen dispatch id=23 postload=");
    const auto window = srhd_awa::platform::win32_compat::MainWindow();
    const auto click = [&](const char* marker) {
      const auto at = dispatch == std::string::npos ? dispatch : lines.find(marker, dispatch);
      int l{}, t{}, r{}, b{};
      return at != std::string::npos &&
          std::sscanf(lines.c_str() + at + std::strlen(marker), "%d top=%d right=%d bottom=%d",
                      &l, &t, &r, &b) == 4 && r > l && b > t &&
          srhd_awa::platform::win32_compat::PostHostLeftClick(window, (l+r)/2, (t+b)/2);
    };
    if (dispatch != std::string::npos &&
        lines.find("screen Run first frame attempted", dispatch) != std::string::npos &&
        click("save_slot0_edit_bounds left=")) {
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
      srhd_awa::platform::win32_compat::PostHostKey(window, 0x23);
      for (unsigned i = 0; i < 55; ++i) {
        srhd_awa::platform::win32_compat::PostHostKey(window, 0x08);
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
      }
      const auto* requested = std::getenv("E2E513_HOST_SAVE_NAME");
      const auto name = std::filesystem::u8path(requested ? requested : "E2E512MANUAL").u16string();
      if (!srhd_awa::platform::win32_compat::PostHostText(window, name)) return;
      srhd_awa::platform::stage_log::Log("HOST manual slot name sent");
      std::this_thread::sleep_for(std::chrono::seconds(1));
      if (click("save_save_bounds left="))
        srhd_awa::platform::stage_log::Log("HOST manual save button clicked");
      return;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}

void DriveOriginalGameKeys(const std::filesystem::path& stage,
                           const std::atomic<bool>& running,
                           bool start_game, bool select_dialog,
                           bool mouse_new_game, bool advance_dialog,
                           bool quicksave, bool takeoff, bool manual_save) {
  const auto log = stage / "sdmc:/switch/space-rangers-hd-a-war-apart/logs/e2e.log";
  constexpr auto kMenu = "screen dispatch id=1 postload=";
  constexpr auto kReady = "screen Run OnOpen ready";
  bool new_game_sent = false;
  bool start_game_sent = false;
  bool introduction_sent = false;
  std::size_t last_choice = 0;
  unsigned choices_sent = 0;
  const auto turns_requested = std::getenv("E2E59_HOST_END_TURNS") ?
      std::max(0, std::atoi(std::getenv("E2E59_HOST_END_TURNS"))) : 0;
  unsigned turns_sent = 0;
  bool takeoff_sent = false;
  bool first_map_orders_seen = false;
  bool swipe_sent = false;
  std::chrono::steady_clock::time_point swipe_deadline{};
  bool flight_menu_sent = false, flight_menu_closed = false, flight_menu_resumed = false;
  unsigned cancel_stage = 0, cancel_turn = 0, cancel_taps = 0, cancel_releases = 0;
  unsigned menu_cycles = 0;
  bool help_requested = false, help_acknowledged = false;
  std::size_t menu_click_at = 0, menu_close_at = 0;
  const auto inject_map_input = [&](srhd_awa::platform::input_platform::RawInput input) {
    namespace bridge = srhd_awa::platform::win32_compat;
    const auto revision = bridge::InjectHostInputTracked(input);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (running.load() && std::chrono::steady_clock::now() < deadline) {
      if (bridge::HostInputConsumed(revision)) return true;
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    bridge::InjectHostInput({});
    if (running.load()) srhd_awa::platform::stage_log::Log("FAIL HOST map input was not sampled");
    return false;
  };
  while (running.load()) {
    std::string lines;
    try {
      std::ifstream stream(log);
      if (stream)
        lines.assign(std::istreambuf_iterator<char>(stream),
                     std::istreambuf_iterator<char>());
    } catch (const std::ios_base::failure&) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      continue;
    }
    if (!lines.empty()) {
      const auto menu = lines.find(kMenu);
      const auto settings = lines.find("screen dispatch id=33 postload=");
      const bool ready_to_send = !new_game_sent
          ? menu != std::string::npos && lines.find(kReady, menu) != std::string::npos
          : !start_game_sent
            ? start_game && settings != std::string::npos &&
              lines.find("screen Run frames=60", settings) != std::string::npos
            : !introduction_sent &&
              lines.find("introduction status=continue-enabled") != std::string::npos;
      const bool awaiting_music_fault = start_game_sent && !introduction_sent &&
          std::getenv("E2E511_HOST_MUSIC_OOM") &&
          (lines.find("HOST music file worker injected bad_alloc generation_stage=8") == std::string::npos ||
           lines.find("worker exception class=N13EC_FileStream13TFileStreamECE") == std::string::npos);
      const auto ui_snapshot = lines.find("introduction ui_snapshot ");
      const bool awaiting_ui_snapshots = start_game_sent && !introduction_sent &&
          std::getenv("E2E511_HOST_WAIT_UI_SNAPSHOTS") &&
          (ui_snapshot == std::string::npos ||
           lines.find("introduction ui_snapshot ", ui_snapshot + 1) == std::string::npos);
      if (ready_to_send && !awaiting_music_fault && !awaiting_ui_snapshots) {
        const auto window = srhd_awa::platform::win32_compat::MainWindow();
        if (window) {
          if (!new_game_sent && mouse_new_game) {
            const auto bounds = lines.find("menu_new_bounds left=");
            int left = 0, top = 0, right = 0, bottom = 0;
            if (bounds == std::string::npos ||
                std::sscanf(lines.c_str() + bounds,
                            "menu_new_bounds left=%d top=%d right=%d bottom=%d",
                            &left, &top, &right, &bottom) != 4 ||
                left >= right || top >= bottom ||
                !srhd_awa::platform::win32_compat::PostHostLeftClick(
                    window, (left + right) / 2, (top + bottom) / 2))
              continue;
          } else if (start_game_sent && std::getenv("E2E511_HOST_TOUCH_CONTINUE")) {
            const auto bounds = lines.find("introduction status=continue-enabled left=");
            int left{}, top{}, right{}, bottom{};
            if (bounds == std::string::npos ||
                std::sscanf(lines.c_str() + bounds,
                    "introduction status=continue-enabled left=%d top=%d right=%d bottom=%d",
                    &left, &top, &right, &bottom) != 4 ||
                left >= right || top >= bottom) continue;
            // Exercise the same normalization, touch provenance and message
            // queue used on Switch, before the real GI hit test and callback.
            srhd_awa::platform::input_platform::RawInput touch{};
            touch.touch = true;
            touch.touch_x = (left + right) / 2;
            touch.touch_y = (top + bottom) / 2;
            srhd_awa::platform::stage_log::Log("HOST introduction raw touch begin");
            srhd_awa::platform::win32_compat::InjectHostInput(touch);
            // A latest-state host source has no physical HID history. Do not
            // release a pulse before a busy UI has sampled its down edge.
            bool down_observed = false;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (running.load() && std::chrono::steady_clock::now() < deadline) {
              std::ifstream observed(log);
              const std::string snapshot{std::istreambuf_iterator<char>(observed),
                                         std::istreambuf_iterator<char>()};
              const auto begin = snapshot.rfind("HOST introduction raw touch begin");
              if (begin != std::string::npos && snapshot.find(
                    "introduction input phase=return message=513", begin) != std::string::npos) {
                down_observed = true;
                break;
              }
              std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            srhd_awa::platform::win32_compat::InjectHostInput({});
            srhd_awa::platform::stage_log::Log("HOST introduction raw touch release");
            if (!down_observed) {
              srhd_awa::platform::stage_log::Log("FAIL HOST introduction raw touch down not observed");
              return;
            }
          } else if (start_game_sent && std::getenv("E2E511_HOST_MOUSE_CONTINUE")) {
            const auto bounds = lines.find("introduction status=continue-enabled left=");
            int left{}, top{}, right{}, bottom{};
            if (bounds == std::string::npos ||
                std::sscanf(lines.c_str() + bounds,
                    "introduction status=continue-enabled left=%d top=%d right=%d bottom=%d",
                    &left, &top, &right, &bottom) != 4 ||
                left >= right || top >= bottom ||
                !srhd_awa::platform::win32_compat::PostHostLeftClick(
                    window, (left + right) / 2, (top + bottom) / 2)) continue;
          } else {
            srhd_awa::platform::win32_compat::PostHostReturnKey(window);
          }
          if (!new_game_sent) {
            if (!start_game) return;
            new_game_sent = true;
          } else if (!start_game_sent) {
            start_game_sent = true;
          } else {
            introduction_sent = true;
            if (!select_dialog) return;
          }
        }
      }
      if (select_dialog && introduction_sent) {
        if (takeoff && std::getenv("E2E5_HOST_MAP_MENU_CYCLES")) {
          const auto dispatch = lines.rfind("screen dispatch id=");
          const auto window = srhd_awa::platform::win32_compat::MainWindow();
          if (dispatch != std::string::npos && window) {
            if (lines.compare(dispatch, std::strlen("screen dispatch id=25 "), "screen dispatch id=25 ") == 0 &&
                lines.find("screen Run frames=10", dispatch) != std::string::npos &&
                menu_close_at < dispatch) {
              if (std::getenv("E2E513_HOST_HELP") && !help_requested) {
                help_requested = srhd_awa::platform::win32_compat::PostHostKey(window, 'H');
              } else if (help_requested && lines.find("game help closed") == std::string::npos) {
                const auto opened = lines.find("game help opened", dispatch);
                if (!help_acknowledged && opened != std::string::npos &&
                    lines.find("screen Run first frame attempted", opened) != std::string::npos)
                  help_acknowledged = srhd_awa::platform::win32_compat::PostHostReturnKey(window);
              } else if (srhd_awa::platform::win32_compat::PostHostKey(window, 0x1b)) {
                menu_close_at = dispatch;
              }
            } else if (lines.compare(dispatch, std::strlen("screen dispatch id=16 "), "screen dispatch id=16 ") == 0 &&
                       lines.find("frames=60", dispatch) != std::string::npos &&
                       lines.find("HOST map orders ready", dispatch) != std::string::npos &&
                       menu_click_at < dispatch) {
              if (menu_click_at) ++menu_cycles;
              if (menu_cycles == 5) {
                srhd_awa::platform::stage_log::Log("HOST map menu cycles PASS count=5");
                return;
              }
              if (srhd_awa::platform::win32_compat::PostHostKey(window, 0x1b))
                menu_click_at = dispatch;
            }
          }
        }
        if (flight_menu_sent && !flight_menu_closed) {
          const auto opened = lines.rfind("screen dispatch id=25 ");
          if (opened != std::string::npos && lines.find("frames=60", opened) != std::string::npos) {
            const auto window = srhd_awa::platform::win32_compat::MainWindow();
            flight_menu_closed = window && srhd_awa::platform::win32_compat::PostHostKey(window, 0x1b);
          }
          std::this_thread::sleep_for(std::chrono::milliseconds(100));
          continue;
        }
        if (flight_menu_closed && !flight_menu_resumed) {
          const auto dispatch = lines.rfind("screen dispatch id=");
          if (dispatch == std::string::npos || lines.compare(dispatch, std::strlen("screen dispatch id=16 "), "screen dispatch id=16 ") != 0 ||
              lines.find("frames=60", dispatch) == std::string::npos) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
          }
          flight_menu_resumed = true;
          srhd_awa::platform::stage_log::Log("HOST flight menu opened 60 frames and resumed 60 frames PASS");
        }
        if (turns_requested) {
          const auto dispatch = lines.rfind("screen dispatch id=");
          const auto target = takeoff ? "screen dispatch id=16 " : "screen dispatch id=4 ";
          unsigned completed = 0;
          for (auto offset = lines.find("turn operation=end-turn-ui"); offset != std::string::npos;
               offset = lines.find("turn operation=end-turn-ui", offset + 1)) ++completed;
          if (takeoff) {
            completed = 0;
            for (auto offset = lines.find("HOST map orders ready"); offset != std::string::npos;
                 offset = lines.find("HOST map orders ready", offset + 1)) ++completed;
            if (completed && !first_map_orders_seen) {
              first_map_orders_seen = true;
              turns_sent = 0; // A Space during the takeoff film only requests a break.
            }
            if (completed) --completed; // First order-mode entry is the initial map, not a completed day.
          }
          if (dispatch != std::string::npos && lines.compare(dispatch, std::strlen(target), target) == 0 &&
              lines.find("frames=60", dispatch) != std::string::npos) {
            if (takeoff && first_map_orders_seen && !flight_menu_sent && std::getenv("E2E511_HOST_FLIGHT_MENU")) {
              srhd_awa::platform::input_platform::RawInput button{};
              // The actual bottom-left game-menu control from the hardware report.
              button.touch = true; button.touch_x = 47; button.touch_y = 680;
              srhd_awa::platform::win32_compat::InjectHostInput(button);
              std::this_thread::sleep_for(std::chrono::milliseconds(150));
              srhd_awa::platform::win32_compat::InjectHostInput({});
              srhd_awa::platform::stage_log::Log("HOST flight menu button injected x=47 y=680");
              flight_menu_sent = true;
              continue;
            }
            if (takeoff && first_map_orders_seen && std::getenv("E2E59_HOST_MAP_SWIPE")) {
              if (!swipe_sent) {
                srhd_awa::platform::input_platform::RawInput touch{};
                touch.touch = true; touch.touch_x = 500; touch.touch_y = 350;
                if (!inject_map_input(touch)) return;
                touch.touch_x = 620; touch.touch_y = 420;
                if (!inject_map_input(touch) || !inject_map_input({})) return;
                srhd_awa::platform::stage_log::Log("HOST map swipe samples consumed");
                swipe_sent = true;
                swipe_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                continue;
              }
              if (lines.find("HOST native map swipe moved=1 ship_order_preserved=1") == std::string::npos) {
                if (std::chrono::steady_clock::now() >= swipe_deadline) {
                  srhd_awa::platform::stage_log::Log("FAIL HOST map swipe was not confirmed");
                  return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                continue;
              }
            }
            if (takeoff && first_map_orders_seen && std::getenv("E2E59_HOST_MAP_CANCEL") && cancel_stage < 3) {
              const auto count = [&](const char* marker) {
                unsigned result = 0;
                for (auto pos = lines.find(marker); pos != std::string::npos; pos = lines.find(marker, pos + 1)) ++result;
                return result;
              };
              if (cancel_stage == 0) {
                cancel_taps = count("HOST native map tap committed");
                srhd_awa::platform::input_platform::RawInput touch{};
                touch.touch = true; touch.touch_x = 500; touch.touch_y = 350;
                if (!inject_map_input(touch)) return;
                const auto window = srhd_awa::platform::win32_compat::MainWindow();
                if (window && srhd_awa::platform::win32_compat::PostHostKey(window, 0x20)) {
                  cancel_turn = completed + 1; turns_sent = cancel_turn; cancel_stage = 1;
                }
              } else if (cancel_stage == 1 && completed >= cancel_turn) {
                cancel_releases = count("HOST native map touch release without capture");
                if (!inject_map_input({})) return;
                cancel_stage = 2;
              } else if (cancel_stage == 2 && count("HOST native map touch release without capture") > cancel_releases) {
                if (count("HOST native map tap committed") == cancel_taps &&
                    lines.find("HOST native map touch canceled by mode change") != std::string::npos) {
                  srhd_awa::platform::stage_log::LogCampaignTrace("HOST native canceled gesture released without tap PASS");
                  cancel_stage = 3;
                } else {
                  srhd_awa::platform::stage_log::LogCampaignTrace("HOST native canceled gesture FAILED");
                  return;
                }
              }
              std::this_thread::sleep_for(std::chrono::milliseconds(100));
              continue;
            }
            if (completed >= static_cast<unsigned>(turns_requested)) return;
            if (completed >= turns_sent) {
              const auto window = srhd_awa::platform::win32_compat::MainWindow();
              if (window && srhd_awa::platform::win32_compat::PostHostKey(window, 0x20)) ++turns_sent;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            continue;
          }
        }
        if (takeoff) {
          const auto hangar = lines.find("screen dispatch id=4 postload=");
          if (!takeoff_sent && hangar != std::string::npos &&
              lines.find("screen Run frames=60", hangar) != std::string::npos) {
            const auto window = srhd_awa::platform::win32_compat::MainWindow();
            // Position taken from the supplied 1280x720 hardware input trace.
            if (window && srhd_awa::platform::win32_compat::PostHostLeftClick(
                              window, 664, 597)) {
              if (!turns_requested && !std::getenv("E2E5_HOST_MAP_MENU_CYCLES")) return;
              takeoff_sent = true;
            }
          }
        }
        if (quicksave) {
          const auto hangar = lines.find("screen dispatch id=4 postload=");
          if (hangar != std::string::npos &&
              lines.find("screen Run frames=60", hangar) != std::string::npos) {
            const auto window = srhd_awa::platform::win32_compat::MainWindow();
            if (window && srhd_awa::platform::win32_compat::PostHostKey(window, 0x74))
              return;  // VK_F5, original TfPanelMain::QuickSave shortcut.
          }
        }
        if (manual_save) {
          const auto hangar = lines.find("screen dispatch id=4 postload=");
          if (hangar != std::string::npos &&
              lines.find("screen Run frames=60", hangar) != std::string::npos) {
            const auto window = srhd_awa::platform::win32_compat::MainWindow();
            if (window && srhd_awa::platform::win32_compat::PostHostKey(window, 0x71)) {
              srhd_awa::platform::stage_log::Log("HOST manual save F2 requested");
              DriveManualSlot(log, running);
              return;
            }
          }
        }
        if (advance_dialog && lines.find("screen returned id=20") != std::string::npos) {
          std::this_thread::sleep_for(std::chrono::milliseconds(100));
          continue;
        }
        if (choices_sent >= (advance_dialog ? 8u : 1u)) return;
        const auto callbacks = [&lines] {
          constexpr auto kCallback = "dialog choice callback complete";
          unsigned count = 0;
          for (auto offset = lines.find(kCallback); offset != std::string::npos;
               offset = lines.find(kCallback, offset + 1)) ++count;
          return count;
        }();
        if (callbacks < choices_sent) {
          std::this_thread::sleep_for(std::chrono::milliseconds(100));
          continue;
        }
        constexpr auto kChoice = "dialog choice ready x=";
        const auto choice = lines.rfind(kChoice);
        int x = -1, y = -1;
        if (choice != std::string::npos && choice > last_choice &&
            std::sscanf(lines.c_str() + choice, "dialog choice ready x=%d y=%d",
                        &x, &y) == 2 && x >= 0 && y >= 0) {
          const auto window = srhd_awa::platform::win32_compat::MainWindow();
          if (window && srhd_awa::platform::win32_compat::PostHostLeftClick(window, x, y)) {
            last_choice = choice;
            ++choices_sent;
            if (!advance_dialog) return;
          }
        }
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}

void DriveOriginalGameLoad(const std::filesystem::path& stage,
                           const std::atomic<bool>& running,
                           bool expect_rejection) {
  const auto log = stage / "sdmc:/switch/space-rangers-hd-a-war-apart/logs/e2e.log";
  const auto game_log = stage / "user/config/########.log";
  bool menu_clicked = false;
  bool save_clicked = false;
  bool ship_open_requested = false;
  bool ship_close_requested = false;
  auto ship_closed_at = std::chrono::steady_clock::time_point{};
  auto rejection_at = std::chrono::steady_clock::time_point{};
  bool rejection_acknowledged = false;
  const auto* load_turns_env = std::getenv("E2E5_HOST_LOAD_END_TURNS");
  const unsigned load_turns_target = load_turns_env ?
      static_cast<unsigned>(std::clamp(std::atoi(load_turns_env), 1, 10)) : 1u;
  const bool resave_after_load = std::getenv("E2E5_HOST_RESAVE_AFTER_LOAD") != nullptr;
  unsigned load_turns_sent = 0;
  auto last_turn_key_at = std::chrono::steady_clock::time_point{};
  while (running.load()) {
    std::string lines;
    try {
      std::ifstream stream(log);
      if (stream)
        lines.assign(std::istreambuf_iterator<char>(stream),
                     std::istreambuf_iterator<char>());
    } catch (const std::ios_base::failure&) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      continue;
    }
    if (save_clicked) {
      if (expect_rejection) {
        std::ifstream stream(game_log);
        const std::string game_lines{std::istreambuf_iterator<char>(stream),
                                     std::istreambuf_iterator<char>()};
        if (game_lines.find("E2E5 LOAD_REJECTED worker failure") != std::string::npos &&
            rejection_at == std::chrono::steady_clock::time_point{})
          rejection_at = std::chrono::steady_clock::now();
        if (rejection_at != std::chrono::steady_clock::time_point{} &&
            !rejection_acknowledged &&
            std::chrono::steady_clock::now() - rejection_at >= std::chrono::seconds(1)) {
          const auto window = srhd_awa::platform::win32_compat::MainWindow();
          if (window && srhd_awa::platform::win32_compat::PostHostReturnKey(window)) {
            rejection_acknowledged = true;
            srhd_awa::platform::stage_log::Log("HOST load rejection dialog acknowledged");
          }
        }
        const auto load = lines.find("screen dispatch id=24 postload=");
        if (rejection_acknowledged && load != std::string::npos &&
            lines.find("screen dispatch id=1 postload=", load) != std::string::npos) {
          srhd_awa::platform::stage_log::Log("HOST load rejection returned to menu");
          return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        continue;
      }
      if (ship_open_requested) {
        const auto open = lines.find("ship_equipment_open");
        if (!ship_close_requested && open != std::string::npos &&
            lines.find("screen Run frames=60", open) != std::string::npos) {
          const auto window = srhd_awa::platform::win32_compat::MainWindow();
          if (window && srhd_awa::platform::win32_compat::PostHostKey(window, 0x1b))
            ship_close_requested = true;  // VK_ESCAPE in original ship screen.
        }
        if (ship_close_requested) {
          const auto closed = lines.find("ship_equipment_closed", open);
          if (closed != std::string::npos &&
              ship_closed_at == std::chrono::steady_clock::time_point{})
            ship_closed_at = std::chrono::steady_clock::now();
          if (ship_closed_at != std::chrono::steady_clock::time_point{}) {
            const auto now = std::chrono::steady_clock::now();
            unsigned completed = 0;
            for (auto at = lines.find("turn operation=end-turn-ui", open);
                 at != std::string::npos;
                 at = lines.find("turn operation=end-turn-ui", at + 1)) ++completed;
            if (completed >= load_turns_target &&
                load_turns_sent == load_turns_target) {
              if (std::getenv("E2E513_HOST_MANUAL_AFTER_LOAD")) {
                const auto window = srhd_awa::platform::win32_compat::MainWindow();
                if (window && srhd_awa::platform::win32_compat::PostHostKey(window, 0x71)) {
                  srhd_awa::platform::stage_log::Log("HOST loaded AutoSave post-turn manual requested");
                  DriveManualSlot(log, running);
                }
                return;
              }
              if (!resave_after_load) return;
              const auto window = srhd_awa::platform::win32_compat::MainWindow();
              if (window && srhd_awa::platform::win32_compat::PostHostKey(window, 0x74)) {
                srhd_awa::platform::stage_log::Log("HOST load post-turn quicksave requested");
                return;  // VK_F5; probe verifies the committed file.
              }
            } else if (load_turns_sent < load_turns_target &&
                       completed >= load_turns_sent &&
                       now - (load_turns_sent ? last_turn_key_at : ship_closed_at) >=
                           std::chrono::seconds(2)) {
              const auto window = srhd_awa::platform::win32_compat::MainWindow();
              if (window && srhd_awa::platform::win32_compat::PostHostKey(window, 0x20)) {
                ++load_turns_sent;
                last_turn_key_at = now;
              }
            }
          }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        continue;
      }
      const auto load = lines.find("screen dispatch id=24 postload=");
      auto hangar = std::string::npos;
      if (load != std::string::npos) {
        for (const auto* checkpoint : {"screen dispatch id=4 postload=",
                                     "screen dispatch id=5 postload=",
                                     "screen dispatch id=6 postload="}) {
          const auto found = lines.find(checkpoint, load);
          if (found != std::string::npos && (hangar == std::string::npos || found < hangar)) hangar = found;
        }
      }
      if (hangar != std::string::npos &&
          lines.find("screen Run frames=60", hangar) != std::string::npos) {
        const auto window = srhd_awa::platform::win32_compat::MainWindow();
        if (window && srhd_awa::platform::win32_compat::PostHostKey(window, 'S'))
          ship_open_requested = true;  // Original Hangar shortcut.
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      continue;
    }
    const auto dispatch = lines.find(menu_clicked ? "screen dispatch id=23 postload="
                                                  : "screen dispatch id=1 postload=");
    const auto bounds = lines.find(menu_clicked ? "save_load_bounds left="
                                                : "menu_load_bounds left=", dispatch);
    if (dispatch != std::string::npos && bounds != std::string::npos &&
        lines.find("screen Run frames=60", dispatch) != std::string::npos) {
      int left = 0, top = 0, right = 0, bottom = 0;
      const char* pattern = menu_clicked
          ? "save_load_bounds left=%d top=%d right=%d bottom=%d"
          : "menu_load_bounds left=%d top=%d right=%d bottom=%d";
      if (std::sscanf(lines.c_str() + bounds, pattern,
                      &left, &top, &right, &bottom) == 4 &&
          left < right && top < bottom) {
        const auto window = srhd_awa::platform::win32_compat::MainWindow();
        if (window && srhd_awa::platform::win32_compat::PostHostLeftClick(
                          window, (left + right) / 2, (top + bottom) / 2)) {
          if (menu_clicked) {
            save_clicked = true;
            continue;
          }
          menu_clicked = true;
        }
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
}
}  // namespace

// Test-only entrypoint. The original ProgramMain still performs startup and
// runs the game; only its game and user roots are supplied by the host rig.
int main() {
#if defined(SRHD_PERFORMANCE_DIAGNOSTICS)
  srhd_awa::platform::perf515::Session perf_session(srhd_awa::platform::stage_log::kRoot);
#endif
  auto stage = std::filesystem::current_path();
  const char* installed = std::getenv("E2E5_GAME_ROOT");
  const auto game = installed && *installed
      ? std::filesystem::canonical(installed)
      : stage / "game";
  const auto user = stage / "user";
  if (installed && *installed) {
    const auto relative = std::filesystem::weakly_canonical(stage).lexically_relative(game);
    if (relative.empty() || *relative.begin() != "..") return 2;
  }
  if (!installed || !*installed) std::filesystem::create_directories(game);
  if (std::filesystem::is_symlink(user)) return 3;
  srhd_awa::platform::game_path::SetRoot(game.string());
  srhd_awa::platform::user_root::SetRoot(user.string());
  if (!srhd_awa::platform::user_root::EnsureLayout()) return 4;
  GR_Main::OverrideGameUserDirectory =
      pas::WideString((user / "config").u16string().c_str());
  if (std::getenv("SRHD_HOSTVIEW_OSK"))
    srhd_awa::platform::campaign_text_entry::SetHostBackend(&HostViewKeyboard, &stage);
  else if (std::getenv("E2E515_HOST_ROUTE_OSK"))
    srhd_awa::platform::campaign_text_entry::SetHostBackend(&RouteKeyboard);
  std::atomic<bool> running{true};
  std::thread new_game_driver;
  const char* drive = std::getenv("E2E5_HOST_AUTO_NEW_GAME");
  const char* start = std::getenv("E2E5_HOST_AUTO_START_GAME");
  const char* select = std::getenv("E2E5_HOST_AUTO_SELECT_DIALOG");
  const char* advance = std::getenv("E2E5_HOST_AUTO_ADVANCE_DIALOG");
  const char* quicksave = std::getenv("E2E5_HOST_AUTO_QUICKSAVE");
  const char* manual_save = std::getenv("E2E5_HOST_MANUAL_SAVE");
  const char* takeoff = std::getenv("E2E5_HOST_AUTO_TAKEOFF");
  const char* mouse_new = std::getenv("E2E5_HOST_MOUSE_NEW_GAME");
  const char* load_save = std::getenv("E2E5_HOST_LOAD_SAVE");
  const char* expect_rejection = std::getenv("E2E5_HOST_EXPECT_LOAD_REJECTION");
  const char* options = std::getenv("E2E5_HOST_AUTO_OPTIONS");
  const char* menu_probe = std::getenv("E2E5_HOST_MENU_PROBE");
  const bool exit_from_menu = std::getenv("E2E5_HOST_EXIT_FROM_MENU") != nullptr;
  if (const auto* mailbox = std::getenv("SRHD_HOSTVIEW_MAILBOX"))
    new_game_driver = std::thread(DriveRawPadMailbox, std::filesystem::path(mailbox), std::cref(running));
  else if (std::getenv("E2E515_HOST_PAD_MAILBOX"))
    new_game_driver = std::thread(DriveRawPadMailbox, stage, std::cref(running));
  else if (menu_probe && (*menu_probe == 'M' || *menu_probe == 'A'))
    new_game_driver = std::thread(DriveMenuProbe, stage, std::cref(running), *menu_probe);
  else if (exit_from_menu)
    new_game_driver = std::thread(DriveMenuExit, stage, std::cref(running));
  else if (load_save && *load_save == '1')
    new_game_driver = std::thread(DriveOriginalGameLoad, stage, std::cref(running),
                                  expect_rejection && *expect_rejection == '1');
  else if (options && *options == '1')
    new_game_driver = std::thread(DriveOriginalOptions, stage, std::cref(running));
  else if ((drive && *drive == '1') || (start && *start == '1') ||
      (select && *select == '1') || (mouse_new && *mouse_new == '1') ||
      (advance && *advance == '1') || (quicksave && *quicksave == '1') ||
      (takeoff && *takeoff == '1') || (manual_save && *manual_save == '1'))
    new_game_driver = std::thread(DriveOriginalGameKeys, stage,
                                  std::cref(running),
                                  (start && *start == '1') || (select && *select == '1') ||
                                      (advance && *advance == '1') || (quicksave && *quicksave == '1') ||
                                      (takeoff && *takeoff == '1') || (manual_save && *manual_save == '1'),
                                  (select && *select == '1') || (advance && *advance == '1') ||
                                      (quicksave && *quicksave == '1') || (takeoff && *takeoff == '1') ||
                                      (manual_save && *manual_save == '1'),
                                  mouse_new && *mouse_new == '1',
                                  (advance && *advance == '1') || (quicksave && *quicksave == '1') ||
                                      (takeoff && *takeoff == '1') || (manual_save && *manual_save == '1'),
                                  quicksave && *quicksave == '1',
                                  takeoff && *takeoff == '1',
                                  manual_save && *manual_save == '1');
  Rangers::ProgramMain();
  running = false;
  if (new_game_driver.joinable()) new_game_driver.join();
  if (!srhd_awa::platform::stage_log::FirstFailure().empty()) {
    srhd_awa::platform::stage_log::LogBootFailed();
    std::_Exit(1);
  }
  if (!srhd_awa::platform::stage_log::BootReady()) {
    srhd_awa::platform::stage_log::Log("BOOT RETURNED EARLY");
    return 1;
  }
  if (exit_from_menu) std::fputs("HOST ProgramMain returned after menu exit\n", stderr);
  return 0;
}
