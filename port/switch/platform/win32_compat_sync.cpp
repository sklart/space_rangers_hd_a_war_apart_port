#include "win32_compat_sync.hpp"

#include "win32_events.hpp"
#include "stage_log.hpp"
#include "threading.hpp"
#include "win32_handles.hpp"
#include "win32_compat_files.hpp"
#include "runtime.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace srhd_awa::platform::win32_compat {
namespace {
constexpr std::uint32_t kCurrentThreadPseudoHandle = 0xfffffffeu;

std::uint32_t CreateEventThunk(void*, std::int32_t manual_reset,
                               std::int32_t initial_state, std::uint8_t*) {
  // Allocate frontend ownership before creating a backend which must be closed.
  const auto payload = std::make_shared<std::uint32_t>(0);
  const auto token = Handles().Allocate(HandleType::Event, payload);
  if (!token) return 0;
  bool published = false;
  pas::ScopeExit rollback = [&]() noexcept {
    if (!published) Handles().Close(token, HandleType::Event);
  };
  *payload = win32_events::Create(manual_reset != 0, initial_state != 0);
  if (!*payload) return 0;
  published = true;
  return token;
}

std::uint32_t CreateThreadThunk(void*, std::uint32_t,
                                threading::Entry entry, void* parameter,
                                std::uint32_t flags, std::uint32_t* thread_id) {
  if (!thread_id) { SetLastError(kErrorInvalidParameter); return 0; }
  const auto payload = std::make_shared<std::uint32_t>(0);
  const auto token = Handles().Allocate(HandleType::Thread, payload);
  if (!token) return 0;
  bool published = false;
  pas::ScopeExit rollback = [&]() noexcept {
    if (!published) Handles().Close(token, HandleType::Thread);
  };
  *payload = threading::Create(entry, parameter, (flags & 4u) != 0, thread_id);
  if (!*payload) return 0;
  published = true;
  return token;
}

std::uint32_t Backend(std::uint32_t token, HandleType type,
                      bool probe = false) {
  const auto object = probe ? Handles().TryLookup(token, type)
                            : Handles().Lookup(token, type);
  return object ? *static_cast<std::uint32_t*>(object.get()) : 0;
}

std::int32_t SetEventThunk(std::uint32_t token) {
  const auto backend = Backend(token, HandleType::Event);
  return backend && win32_events::Set(backend) ? 1 : 0;
}

std::int32_t ResetEventThunk(std::uint32_t token) {
  const auto backend = Backend(token, HandleType::Event);
  return backend && win32_events::Reset(backend) ? 1 : 0;
}

std::uint32_t WaitForSingleObjectThunk(std::uint32_t token,
                                       std::uint32_t timeout) {
  if (const auto event = Backend(token, HandleType::Event, true))
    return win32_events::WaitOne(event, timeout);
  if (const auto thread = Backend(token, HandleType::Thread, true))
    return threading::Wait(thread, timeout);
  Handles().Lookup(token, HandleType::Event); // One diagnostic for a truly invalid token.
  return win32_events::kWaitFailed;
}

std::uint32_t WaitForMultipleObjectsThunk(std::uint32_t count,
                                          const std::uint32_t* tokens,
                                          std::int32_t wait_all,
                                          std::uint32_t timeout) {
  if (!tokens || !count || count > 64) {
    SetLastError(kErrorInvalidParameter);
    return win32_events::kWaitFailed;
  }
  std::vector<std::uint32_t> backend;
  backend.reserve(count);
  for (std::uint32_t i = 0; i < count; ++i) {
    const auto event = Backend(tokens[i], HandleType::Event);
    if (!event) { SetLastError(kErrorInvalidHandle); return win32_events::kWaitFailed; }
    backend.push_back(event);
  }
  return win32_events::WaitMany(backend.data(), count, wait_all != 0, timeout);
}

std::int32_t CloseHandleThunk(std::uint32_t token) {
  if (Handles().TryLookup(token, HandleType::File))
    return CloseFileHandle(token) ? 1 : 0;
  if (const auto event = Backend(token, HandleType::Event, true)) {
    if (!Handles().Close(token, HandleType::Event)) return 0;
    return win32_events::Close(event) ? 1 : 0;
  }
  if (const auto thread = Backend(token, HandleType::Thread, true)) {
    if (!Handles().Close(token, HandleType::Thread)) return 0;
    return threading::Close(thread) ? 1 : 0;
  }
  SetLastError(kErrorInvalidHandle);
  stage_log::LogWinApi("INVALID HANDLE operation=CloseHandle");
  return 0;
}

std::uint32_t ResumeThreadThunk(std::uint32_t token) {
  const auto backend = Backend(token, HandleType::Thread);
  return backend ? threading::Resume(backend) : 0xffffffffu;
}

std::uint32_t GetCurrentThreadThunk() { return kCurrentThreadPseudoHandle; }
std::uint32_t GetCurrentThreadIdThunk() { return threading::CurrentId(); }

std::int32_t SetThreadPriorityThunk(std::uint32_t token, std::int32_t priority) {
  const auto backend = token == kCurrentThreadPseudoHandle
      ? threading::CurrentId() : Backend(token, HandleType::Thread);
  return backend && threading::SetPriority(backend, priority) ? 1 : 0;
}

std::int32_t GetThreadPriorityThunk(std::uint32_t token) {
  const auto backend = token == kCurrentThreadPseudoHandle
      ? threading::CurrentId() : Backend(token, HandleType::Thread);
  return backend ? threading::GetPriority(backend) : 0x7fffffff;
}

std::uint32_t OpenEventThunk(std::uint32_t, std::int32_t, std::uint8_t*) {
  SetLastError(kErrorFileNotFound);
  return 0; // Single-instance named event is absent in the Switch process.
}

std::int32_t TerminateThreadThunk(std::uint32_t token, std::uint32_t) {
  if (Backend(token, HandleType::Thread)) {
    SetLastError(kErrorAccessDenied);
    stage_log::LogWinApi("UNSUPPORTED operation=TerminateThread live-thread");
  } else {
    SetLastError(kErrorInvalidHandle);
  }
  return 0;
}

template <class F> ImportAddress Address(F function) {
  return reinterpret_cast<ImportAddress>(function);
}
}  // namespace

bool IsThreadUsable(std::uint32_t token) {
  const auto backend = Backend(token, HandleType::Thread, true);
  return backend && threading::IsUsable(backend);
}

bool PreferCalculationCore(std::uint32_t token) {
  const auto backend = Backend(token, HandleType::Thread, true);
  return backend && threading::PreferCalculationCore(backend);
}

ImportAddress ResolveSyncImport(std::string_view dll, std::string_view symbol) {
  if (dll != "kernel32.dll") return nullptr;
  if (symbol == "CreateEventA") return Address(&CreateEventThunk);
  if (symbol == "CreateThread") return Address(&CreateThreadThunk);
  if (symbol == "SetEvent") return Address(&SetEventThunk);
  if (symbol == "ResetEvent") return Address(&ResetEventThunk);
  if (symbol == "WaitForSingleObject") return Address(&WaitForSingleObjectThunk);
  if (symbol == "WaitForMultipleObjects") return Address(&WaitForMultipleObjectsThunk);
  if (symbol == "CloseHandle") return Address(&CloseHandleThunk);
  if (symbol == "ResumeThread") return Address(&ResumeThreadThunk);
  if (symbol == "GetCurrentThread") return Address(&GetCurrentThreadThunk);
  if (symbol == "GetCurrentThreadId") return Address(&GetCurrentThreadIdThunk);
  if (symbol == "SetThreadPriority") return Address(&SetThreadPriorityThunk);
  if (symbol == "GetThreadPriority") return Address(&GetThreadPriorityThunk);
  if (symbol == "OpenEventA") return Address(&OpenEventThunk);
  if (symbol == "TerminateThread") return Address(&TerminateThreadThunk);
  return nullptr;
}
}  // namespace srhd_awa::platform::win32_compat
