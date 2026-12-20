#pragma once

#include <string>

namespace srhd_awa::platform::user_root {

enum class Layout { Legacy, Product };
void SetRoot(const std::string& root);
void SetRoot(const std::string& root, Layout layout);
std::string ConfigDirectory();
std::string ResolveConfigPath(const std::string& path);
std::string ResolveConfigPath(const char16_t* path);
// Empty for resource keys and paths outside the selected user config root.
std::string ResolveAbsoluteConfigPath(const char16_t* path);
bool ConfigFileExists(const char16_t* path);
bool DeleteConfigFile(const char16_t* path);
bool EnsureLayout();
// Unify retained data from previous product versions without overwriting existing files.
bool NormalizeProductLayout();

}  // namespace srhd_awa::platform::user_root
