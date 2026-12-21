#include "user_root.hpp"
#include "unicode_path.hpp"

#include <filesystem>
#include <cstdio>
#include <string_view>
#include <vector>

namespace srhd_awa::platform::user_root {
namespace {
std::filesystem::path g_root;
Layout g_layout = Layout::Legacy;

bool IsContained(const std::filesystem::path& child, const std::filesystem::path& parent) {
  const auto normalized_child = child.lexically_normal();
  const auto normalized_parent = parent.lexically_normal();
  auto child_part = normalized_child.begin();
  for (auto parent_part = normalized_parent.begin(); parent_part != normalized_parent.end(); ++parent_part, ++child_part) {
    if (child_part == normalized_child.end() || *child_part != *parent_part) return false;
  }
  return true;
}

bool SameAsciiName(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    const auto fold = [](unsigned char value) {
      return value >= 'A' && value <= 'Z' ? value - 'A' + 'a' : value;
    };
    if (fold(static_cast<unsigned char>(a[i])) !=
        fold(static_cast<unsigned char>(b[i]))) return false;
  }
  return true;
}

bool ContainsSave(const std::filesystem::path& directory, std::error_code& error) {
  for (const auto& entry : std::filesystem::directory_iterator(directory, error)) {
    if (error) break;
    if (SameAsciiName(entry.path().extension().string(), ".sav") && entry.is_regular_file(error))
      return true;
  }
  return false;
}
namespace fs = std::filesystem;

bool SafeMigrationPath(const fs::path& path) {
  std::error_code error;
  for (auto cursor = path; !cursor.empty(); cursor = cursor.parent_path()) {
#ifdef __SWITCH__
    // libnx accepts sdmc:/, but not the synthetic parent sdmc: created by
    // std::filesystem's POSIX path parser. The device prefix is immutable.
    if (cursor.generic_string() == "sdmc:") break;
#endif
    const auto status = fs::symlink_status(cursor, error);
    if (error && error != std::errc::no_such_file_or_directory) return false;
    if (fs::is_symlink(status)) return false;
    if (cursor == cursor.parent_path()) break;
  }
  return true;
}

bool MoveLegacyEntry(const fs::path& source, const fs::path& target) {
  std::error_code error;
  const auto status = fs::symlink_status(source, error);
  if (error == std::errc::no_such_file_or_directory || (!error && !fs::exists(status))) return true;
  if (error || !SafeMigrationPath(source) || !SafeMigrationPath(target) ||
      (!fs::is_regular_file(status) && !fs::is_directory(status))) return false;
  fs::create_directories(target.parent_path(), error);
  if (error) return false;
  for (const auto& entry : fs::directory_iterator(target.parent_path(), error)) {
    if (error || SameAsciiName(entry.path().filename().string(), target.filename().string())) {
      std::fprintf(stderr, "[FILESYSTEM] retained legacy entry %s (destination exists)\n", source.generic_string().c_str());
      return false;
    }
  }
  if (error) return false;
  fs::rename(source, target, error);
  return !error;
}

bool MergeLegacyFolder(const fs::path& source, const fs::path& target) {
  std::error_code error;
  const auto status = fs::symlink_status(source, error);
  if (error == std::errc::no_such_file_or_directory || (!error && !fs::exists(status))) return true;
  if (error || !fs::is_directory(status) || !SafeMigrationPath(source) || !SafeMigrationPath(target)) return false;
  std::vector<fs::path> entries;
  for (const auto& entry : fs::directory_iterator(source, error)) {
    if (error) break;
    entries.push_back(entry.path());
  }
  if (error) return false;
  bool complete = true;
  for (const auto& entry : entries)
    if (!MoveLegacyEntry(entry, target / entry.filename())) complete = false;
  if (complete) fs::remove(source, error); // Only removes the now-empty directory.
  return complete && !error;
}

void RemoveEmptyLegacyDirectory(const fs::path& path) {
  std::error_code error;
  if (SafeMigrationPath(path) && fs::is_directory(path, error) && fs::is_empty(path, error) && !error)
    fs::remove(path, error);
}
}  // namespace

void SetRoot(const std::string& root) { SetRoot(root, Layout::Legacy); }

void SetRoot(const std::string& root, Layout layout) {
  g_root = std::filesystem::path(root).lexically_normal();
  g_layout = layout;
}

std::string ConfigDirectory() {
  if (g_root.empty()) return {};
  auto result = (g_root / "config").generic_string();
  if (result.empty() || result.back() != '/') result.push_back('/');
  return result;
}

bool EnsureLayout() {
  if (g_root.empty()) return false;
  std::error_code error;
  std::filesystem::create_directories(g_root / "config", error);
  if (error) return false;
  std::filesystem::create_directories(g_root / "save", error);
  if (error) return false;
  std::filesystem::create_directories(g_root / "logs", error);
  if (error) return false;
  if (g_layout == Layout::Legacy) {
    std::filesystem::create_directories(g_root / "runtime", error);
    return !error;
  }
  std::filesystem::create_directories(g_root / "cache", error);
  return !error;
}

bool NormalizeProductLayout() {
  if (g_layout != Layout::Product || g_root.empty()) return false;
  const auto config = g_root / "config";
  const auto legacy_battle = g_root / "runtime" / "matrixgame" / "SpaceRangersHD";
  bool complete = true;
  std::error_code error;
  if (!SafeMigrationPath(config)) return false;
  std::vector<fs::path> config_entries;
  for (const auto& entry : fs::directory_iterator(config, error)) {
    if (error) break;
    config_entries.push_back(entry.path());
  }
  if (error) return false;
  for (const auto& entry : config_entries) {
    const auto name = entry.filename().string();
    if (SameAsciiName(name, "save")) complete &= MergeLegacyFolder(entry, g_root / "save");
    if (SameAsciiName(name, "screenshots")) complete &= MergeLegacyFolder(entry, g_root / "screenshots");
    if (SameAsciiName(name, "errors")) complete &= MergeLegacyFolder(entry, g_root / "logs" / "errors");
    if (SameAsciiName(name, "########.log")) complete &= MoveLegacyEntry(entry, g_root / "logs" / "legacy-session.log");
  }
  complete &= MergeLegacyFolder(legacy_battle / "Cache", g_root / "cache" / "matrixgame");
  complete &= MergeLegacyFolder(legacy_battle / "Screenshots", g_root / "screenshots");
  RemoveEmptyLegacyDirectory(legacy_battle);
  RemoveEmptyLegacyDirectory(legacy_battle.parent_path());
  RemoveEmptyLegacyDirectory(g_root / "runtime");
  return complete;
}

std::string ResolveConfigPath(const std::string& path) {
  if (g_root.empty() || path.empty()) return {};
  std::string normalized = path;
  for (char& value : normalized) if (value == '\\') value = '/';
  const std::filesystem::path input(normalized);
  if (!input.is_absolute() && input.has_root_name()) return {};
  const std::filesystem::path config = (g_root / "config").lexically_normal();
  const std::filesystem::path saves = (g_root / "save").lexically_normal();
  const auto logs = (g_root / "logs").lexically_normal();
  const auto screenshots = (g_root / "screenshots").lexically_normal();
  const auto separator = normalized.find('/');
  const auto colon = normalized.find(':');
  const bool device_path = colon != std::string::npos && colon < separator;
  // GetGameUserDirectory() already supplies a config-root-relative path.  Do
  // not append config/ again when that path reaches CreateNew/SaveTextFile.
  const bool separate_saves = g_layout == Layout::Product;
  const auto* product_base = separate_saves ? (IsContained(input, saves) ? &saves :
      IsContained(input, logs) ? &logs : IsContained(input, screenshots) ? &screenshots : nullptr) : nullptr;
  const auto resolved = (input.is_absolute() || device_path || product_base ||
                         IsContained(input, config) ? input : config / input).lexically_normal();
  const auto* base = &config;
  if (!IsContained(resolved, config)) {
    if (!product_base || !IsContained(resolved, *product_base)) return {};
    base = product_base;
  }
  std::error_code error;
  auto cursor = *base;
  bool first_component = base == &config;
  for (const auto& part : resolved.lexically_relative(*base)) {
    if (part == ".") continue;
    if (first_component && separate_saves) {
      const auto name = part.string();
      if (SameAsciiName(name, "screenshots")) { cursor = screenshots; first_component = false; continue; }
      if (SameAsciiName(name, "errors")) { cursor = logs / "errors"; first_component = false; continue; }
      if (SameAsciiName(name, "########.log")) cursor = logs;
    }
    if (first_component && SameAsciiName(part.string(), "save")) {
      first_component = false;
      if (separate_saves) {
        cursor = saves;
        continue;
      }
      // Enumerate physical names, rather than stat'ing Save and save and
      // comparing inode identity. libnx reports zero inodes; on SD both
      // spellings can open the same directory while the manifest must retain
      // its actual name for every later publish/readback operation.
      std::vector<std::filesystem::path> directories;
      for (const auto& entry : std::filesystem::directory_iterator(config, error)) {
        if (error) break;
        if (SameAsciiName(entry.path().filename().string(), "save") && entry.is_directory(error))
          directories.push_back(entry.path());
      }
      if (error) return {};
      if (directories.size() > 1) {
        std::filesystem::path populated;
        for (const auto& directory : directories) {
          if (ContainsSave(directory, error)) {
            if (!populated.empty()) return {};
            populated = directory;
          }
          if (error) return {};
        }
        if (populated.empty()) return {};
        cursor = populated;
      } else if (directories.size() == 1) cursor = directories.front();
      else cursor /= part;
      continue;
    }
    first_component = false;
    auto next = cursor / part;
    if (std::filesystem::exists(next, error)) { cursor = next; continue; }
    if (error) return {};
    if (std::filesystem::is_directory(cursor, error)) {
      std::filesystem::path match;
      for (const auto& entry : std::filesystem::directory_iterator(cursor, error)) {
        if (error) break;
        if (!SameAsciiName(entry.path().filename().string(), part.string())) continue;
        if (!match.empty()) return {};
        match = entry.path();
      }
      if (error) return {};
      if (!match.empty()) next = match;
    } else if (error && error != std::errc::no_such_file_or_directory) return {};
    error.clear();
    cursor = next;
  }
  return cursor.generic_string();
}

std::string ResolveConfigPath(const char16_t* path) {
  return path ? ResolveConfigPath(PathUtf8(path)) : std::string{};
}

std::string ResolveAbsoluteConfigPath(const char16_t* path) {
  if (!path || g_root.empty()) return {};
  auto utf8 = PathUtf8(path);
  for (char& c : utf8) if (c == '\\') c = '/';
  const std::filesystem::path input(utf8);
  if (!IsContained(input, g_root / "config") &&
      !(g_layout == Layout::Product && (IsContained(input, g_root / "save") ||
          IsContained(input, g_root / "logs") || IsContained(input, g_root / "screenshots")))) return {};
  return ResolveConfigPath(utf8);
}

bool ConfigFileExists(const char16_t* path) {
  const auto resolved = ResolveConfigPath(path);
  if (resolved.empty()) return false;
  std::error_code error;
  return std::filesystem::is_regular_file(std::filesystem::u8path(resolved), error) && !error;
}

bool DeleteConfigFile(const char16_t* path) {
  const auto resolved = ResolveAbsoluteConfigPath(path);
  if (resolved.empty()) return false;
  const auto file = std::filesystem::u8path(resolved);
  std::error_code error;
  const auto status = std::filesystem::symlink_status(file, error);
  return !error && std::filesystem::is_regular_file(status) &&
         std::filesystem::remove(file, error) && !error;
}

}  // namespace srhd_awa::platform::user_root
