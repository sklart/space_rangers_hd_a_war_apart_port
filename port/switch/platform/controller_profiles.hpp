#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>

namespace srhd_awa::platform::controller_profiles {
inline constexpr int DefaultRobotTurnSensitivity = 35;
inline constexpr int MinimumRobotTurnSensitivity = 10;
inline constexpr int MaximumRobotTurnSensitivity = 100;
inline constexpr int DefaultRobotAimSensitivity = 100;
inline constexpr int MinimumRobotAimSensitivity = 25;
inline constexpr int MaximumRobotAimSensitivity = 200;
inline int ClampRobotTurnSensitivity(int percent) noexcept {
  return std::clamp(percent, MinimumRobotTurnSensitivity, MaximumRobotTurnSensitivity);
}
namespace detail {
inline int ParseSensitivity(std::u16string_view value, int fallback, int minimum, int maximum) noexcept {
  if (value.empty() || value.size() > 3) return fallback;
  int parsed = 0;
  for (const auto digit : value) {
    if (digit < u'0' || digit > u'9') return fallback;
    parsed = parsed * 10 + (digit - u'0');
  }
  return std::clamp(parsed, minimum, maximum);
}
inline std::atomic<int> robot_turn_sensitivity{DefaultRobotTurnSensitivity};
inline std::atomic<int> robot_aim_sensitivity{DefaultRobotAimSensitivity};
}
inline int ParseRobotTurnSensitivity(std::u16string_view value) noexcept {
  return detail::ParseSensitivity(value, DefaultRobotTurnSensitivity, MinimumRobotTurnSensitivity, MaximumRobotTurnSensitivity);
}
inline int ClampRobotAimSensitivity(int percent) noexcept {
  return std::clamp(percent, MinimumRobotAimSensitivity, MaximumRobotAimSensitivity);
}
inline int ParseRobotAimSensitivity(std::u16string_view value) noexcept {
  return detail::ParseSensitivity(value, DefaultRobotAimSensitivity, MinimumRobotAimSensitivity, MaximumRobotAimSensitivity);
}
inline void SetRobotTurnSensitivity(int percent) noexcept {
  detail::robot_turn_sensitivity.store(ClampRobotTurnSensitivity(percent), std::memory_order_relaxed);
}
inline int RobotTurnSensitivity() noexcept {
  return detail::robot_turn_sensitivity.load(std::memory_order_relaxed);
}
inline void SetRobotAimSensitivity(int percent) noexcept {
  detail::robot_aim_sensitivity.store(ClampRobotAimSensitivity(percent), std::memory_order_relaxed);
}
inline int RobotAimSensitivity() noexcept {
  return detail::robot_aim_sensitivity.load(std::memory_order_relaxed);
}

enum class Profile : std::uint8_t { Hybrid, Cursor };
struct Settings {
  Profile profile{Profile::Hybrid};
  int deadzone{5500};
  double pointer_speed{600.0};
  bool invert_x{}, invert_y{}, acceleration{}, swap_confirm_cancel{};
};
inline bool Valid(const Settings& value) {
  return (value.profile == Profile::Hybrid || value.profile == Profile::Cursor) &&
      value.deadzone >= 0 && value.deadzone <= 30000 && std::isfinite(value.pointer_speed) &&
      value.pointer_speed >= 100 && value.pointer_speed <= 2000;
}
inline std::mutex settings_mutex;
inline Settings settings;
inline std::atomic<std::uint64_t> revision{1};
inline Settings Get() { std::lock_guard lock(settings_mutex); return settings; }
inline bool Set(const Settings& value) {
  if (!Valid(value)) return false;
  std::lock_guard lock(settings_mutex);
  settings = value;
  ++revision;
  return true;
}
inline void ResetDefaults() { Set(Settings{}); }
inline std::string Serialize(const Settings& value) {
  std::ostringstream out;
  out << std::setprecision(17) << "1 " << static_cast<int>(value.profile) << ' ' << value.deadzone << ' '
      << value.pointer_speed << ' ' << value.invert_x << ' ' << value.invert_y << ' '
      << value.acceleration << ' ' << value.swap_confirm_cancel << '\n';
  return out.str();
}
inline bool Parse(const std::string& text, Settings& value) {
  std::istringstream in(text);
  Settings candidate;
  int version{}, profile{}, invert_x{}, invert_y{}, acceleration{}, swap{};
  if (!(in >> version >> profile >> candidate.deadzone >> candidate.pointer_speed >>
        invert_x >> invert_y >> acceleration >> swap) || version != 1 ||
      profile < 0 || profile > 1 || invert_x < 0 || invert_x > 1 || invert_y < 0 || invert_y > 1 ||
      acceleration < 0 || acceleration > 1 || swap < 0 || swap > 1) return false;
  in >> std::ws;
  if (!in.eof()) return false;
  candidate.profile = static_cast<Profile>(profile);
  candidate.invert_x = invert_x; candidate.invert_y = invert_y;
  candidate.acceleration = acceleration; candidate.swap_confirm_cancel = swap;
  if (!Valid(candidate)) return false;
  value = candidate;
  return true;
}
} // namespace srhd_awa::platform::controller_profiles
