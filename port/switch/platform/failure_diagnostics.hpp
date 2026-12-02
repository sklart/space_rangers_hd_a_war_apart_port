#pragma once
#include "stage_log.hpp"
#include "heap_reserve.hpp"
#include "clock.hpp"
#include "diagnostics.hpp"
#include <algorithm>
#include <array>
#include <string_view>
#if defined(__SWITCH__)
#include <malloc.h>
#include <unistd.h>
extern "C" char* fake_heap_end;
#endif
namespace srhd_awa::platform::failure_diagnostics {
#if defined(SRHD_RESOURCE_PROFILING)
inline constexpr bool ResourceDetails = SRHD_RESOURCE_PROFILING != 0;
#else
inline constexpr bool ResourceDetails = true;
#endif

// Avoid Log's std::string stage assignment while handling allocation failures.
inline void Write(const char* text) noexcept {
#if defined(SRHD_RANGERS_DISABLE_LEGACY_PROFILING)
  (void)text;
#else
  try {
    std::lock_guard lock(stage_log::g_stage_mutex);
    stage_log::Append("[E2E] ", text);
  } catch (...) {}
#endif
}

inline void ResourceTrace(const char* event, const char* text,
                          diagnostics::Category category = diagnostics::Category::Filesystem) noexcept {
#if defined(SRHD_RANGERS_DISABLE_LEGACY_PROFILING)
  if constexpr (ResourceDetails)
    diagnostics::Event(category, diagnostics::Level::Debug, event, text);
#else
  (void)event;
  (void)category;
  Write(text);
#endif
}

inline void Warning(diagnostics::Category category, const char* event, const char* text) noexcept {
#if defined(SRHD_RANGERS_DISABLE_LEGACY_PROFILING)
  diagnostics::Event(category, diagnostics::Level::Warning, event, text);
#else
  (void)category;
  (void)event;
  Write(text);
#endif
}

inline void CacheKey(std::array<char, 160>& key, std::u16string_view value) noexcept {
  const auto length = std::min(value.size(), key.size() - 1);
  for (std::size_t i = 0; i < length; ++i)
    key[i] = value[i] < 128 ? static_cast<char>(value[i]) : '?';
  key[length] = '\0';
}

class CacheLoadTrace {
#if !defined(SRHD_RESOURCE_PROFILING) || SRHD_RESOURCE_PROFILING
  std::array<char, 160> key_{};
  std::uint64_t started_ = clock::Microseconds();
public:
  explicit CacheLoadTrace(std::u16string_view key) noexcept {
    CacheKey(key_, key);
    char detail[256]{};
    std::snprintf(detail, sizeof(detail), "cache load begin key=%s", key_.data());
    ResourceTrace("cache_load_begin", detail);
  }
  void Finish(int bytes) const noexcept {
    char detail[256]{};
    std::snprintf(detail, sizeof(detail), "cache load end key=%s elapsed_us=%llu bytes=%d", key_.data(),
        static_cast<unsigned long long>(clock::Microseconds() - started_), bytes);
    ResourceTrace("cache_load_end", detail);
  }
#else
public:
  explicit constexpr CacheLoadTrace(std::u16string_view) noexcept {}
  constexpr void Finish(int) const noexcept {}
#endif
};

inline void CacheLoadFailed(std::u16string_view value) noexcept {
  std::array<char, 160> key{};
  CacheKey(key, value);
  char detail[256]{};
  std::snprintf(detail, sizeof(detail), "cache load exception key=%s", key.data());
  Warning(diagnostics::Category::Filesystem, "cache_load_failed", detail);
}

inline void Memory(const char* operation) noexcept {
#if defined(__SWITCH__)
  if constexpr (!ResourceDetails) return;
  const auto stats = mallinfo();
  const auto end = reinterpret_cast<std::uintptr_t>(fake_heap_end);
  const auto brk = reinterpret_cast<std::uintptr_t>(sbrk(0));
  char text[384]{};
  std::snprintf(text, sizeof(text),
      "memory operation=%s arena=%u used=%u free_blocks=%u free_count=%u top_free=%u uncommitted=%llu reserve_bytes=%llu reserve_recoveries=%llu",
      operation, static_cast<unsigned>(stats.arena), static_cast<unsigned>(stats.uordblks),
      static_cast<unsigned>(stats.fordblks), static_cast<unsigned>(stats.ordblks), static_cast<unsigned>(stats.keepcost),
      static_cast<unsigned long long>(brk <= end ? end - brk : 0),
      static_cast<unsigned long long>(heap_reserve::reserved_bytes.load(std::memory_order_relaxed)),
      static_cast<unsigned long long>(heap_reserve::recoveries.load(std::memory_order_relaxed)));
#if defined(SRHD_RANGERS_DISABLE_LEGACY_PROFILING)
  diagnostics::Event(diagnostics::Category::Platform, diagnostics::Level::Debug, "memory_snapshot", text);
#else
  Write(text);
#endif
#else
  (void)operation;
#endif
}
} // namespace srhd_awa::platform::failure_diagnostics
