// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "controller_profiles.hpp"
#include "user_root.hpp"
#include <filesystem>
#include <fstream>

namespace srhd_awa::platform::controller_profile_storage {
namespace detail {
inline std::mutex file_mutex;
inline std::string loaded_path;

inline bool Read(const std::string& path, std::string& text) {
  std::error_code error;
  if (!std::filesystem::is_regular_file(path, error)) return false;
  std::ifstream input(path, std::ios::binary);
  if (!input) return false;
  char bytes[1025]{};
  input.read(bytes, sizeof(bytes));
  if (input.gcount() > 1024 || input.bad()) return false;
  text.assign(bytes, static_cast<std::size_t>(input.gcount()));
  return true;
}

inline bool WriteVerified(const std::string& path, const std::string& text) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  if (!file) return false;
  file.write(text.data(), static_cast<std::streamsize>(text.size()));
  file.close();
  std::string actual;
  return file && Read(path, actual) && actual == text;
}

inline std::string Path() {
  const auto config = user_root::ConfigDirectory();
  return config.empty() ? std::string{} : config + "controller.ini";
}
}

inline void Load() {
  const auto path = detail::Path();
  std::lock_guard lock(detail::file_mutex);
  if (detail::loaded_path == path) return;
  detail::loaded_path = path;
  controller_profiles::Settings value;
  if (!path.empty()) {
    for (const auto& candidate : {path, path + ".bak"}) {
      std::string text;
      if (detail::Read(candidate, text) && controller_profiles::Parse(text, value)) break;
    }
  }
  controller_profiles::Set(value);
}

inline bool Save(const controller_profiles::Settings& value) {
  if (!controller_profiles::Valid(value)) return false;
  const auto path = detail::Path();
  if (path.empty()) return false;
  std::lock_guard lock(detail::file_mutex);
  const auto temporary = path + ".tmp";
  const auto text = controller_profiles::Serialize(value);
  if (!detail::WriteVerified(temporary, text)) return false;

  std::error_code error;
  const bool existed = std::filesystem::exists(path, error);
  if (error) return false;
  std::string previous;
  if (existed) {
    if (!detail::Read(path, previous)) return false;
    controller_profiles::Settings parsed;
    // Keep an existing recovery copy when the primary file is damaged.
    if (controller_profiles::Parse(previous, parsed) &&
        !detail::WriteVerified(path + ".bak", previous)) return false;
  }
  std::filesystem::copy_file(temporary, path, std::filesystem::copy_options::overwrite_existing, error);
  std::string actual;
  if (!error && detail::Read(path, actual) && actual == text) {
    std::filesystem::remove(temporary, error);
    return true;
  }
  if (existed) detail::WriteVerified(path, previous);
  return false;
}
}
