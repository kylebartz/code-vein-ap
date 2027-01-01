// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// winmm.dll, the release candidate (#139, research/release-loader.md): Windows' multimedia DLL's
// exports, forwarded to the system's (winmm.def), and a loader for the mod linked into the same
// DLL. The game imports winmm.dll by name, so Windows loads this one from the game's folder.
//
// The loader gives the mod the hot-reload contract (gml/mod_abi.h) without hot reload: logging to
// code-vein-ap/code-vein-ap.log beside this DLL, hooks through game-mod-libs' HookSet (which
// suspends the other threads while it writes a jump), and state blocks. It has no commands.
//
// Lifecycle, one per process:
// - DllMain only pins this DLL and, once it is pinned, starts the startup thread: nothing else
//   under the loader lock. If the pin fails (or the DLL's path is unknown, so it isn't tried), no
//   thread starts: the mod never runs, nothing is logged (the log is the thread's) and the winmm
//   forwarders work as they do without the mod.
// - The startup thread, given this DLL's handle, first makes the loader's state (The()): if that
//   throws, it ends there, with no log and no retry.
// - It then calls gml_mod_init once, unless start_policy.h refuses: a second copy of
//   the loader is in the process, or a development install is beside it (the hot-reload host loads
//   the mod too). A check that can't be made refuses too.
// - gml_mod_init returning 0 means only that the mod's init returned: the mod's OnInit returns
//   true even when its Start fails (no supported build, no pak). Whether the mod runs in the game
//   is what the mod logs, and the title indicator.
// - gml_mod_shutdown is the contract's explicit unload. A release never unloads the mod: the DLL
//   is pinned, so FreeLibrary can't unmap it. At process exit Windows has already ended the other
//   threads, the game thread among them, before DLL_PROCESS_DETACH, and the mod's Stop needs the
//   game thread; so the loader does nothing there, as the hot-reload host does nothing at exit.
#include <windows.h>
#include <share.h>

#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "gml/host/hooks.h"  // private to game-mod-libs' host (research/release-loader.md)
#include "gml/mod_abi.h"

#include "loader/start_policy.h"

// The mod's init, which GML_MOD exports from code_vein_ap.cc in this same DLL.
// NOLINTNEXTLINE(readability-identifier-naming) -- the contract's name (gml/mod_abi.h)
extern "C" int gml_mod_init(const gml_mod_host* host);

// Types in a named namespace: the DLL must be the same in any build folder (CMakeLists.txt).
namespace cvap::loader {

struct Block {
  void* data;
  size_t size;
};

// What the loader keeps for the mod: made once with new and never destroyed, since the mod's
// threads may still call into it while the process exits.
struct Loader {
  HMODULE self = nullptr;
  std::filesystem::path win64;  // this DLL's folder

  std::mutex log_mutex;
  FILE* log = nullptr;

  std::mutex state_mutex;
  std::map<std::string, Block, std::less<>> blocks;
  gml::host::HookSet hooks;

  gml_mod_host host{};
};

}  // namespace cvap::loader

namespace {

using cvap::loader::Block;
using cvap::loader::Loader;

// Made on the startup thread, never under the loader lock: making it allocates and can throw.
Loader& The() {
  static auto& loader = *new Loader;
  return loader;
}

// Whether The() has been made. Until then nothing may call it: Log returns at once, so a failed
// first making isn't retried on the way out (a static's initializer runs again after a throw).
constinit std::atomic<bool> loader_made{false};

// A line in the log; one that can't be written is lost.
void Log(std::string_view level, std::string_view source, std::string_view message) noexcept {
  if (!loader_made.load(std::memory_order_acquire)) return;
  try {
    SYSTEMTIME t;
    GetLocalTime(&t);
    const std::string line =
        std::format("{:02}:{:02}:{:02}.{:03} {:<5} {:<6} {} {}\n", t.wHour, t.wMinute, t.wSecond,
                    t.wMilliseconds, level, source, GetCurrentProcessId(), message);
    const std::scoped_lock lock(The().log_mutex);
    if (The().log == nullptr) return;
    // NOLINTNEXTLINE(bugprone-unsafe-functions) -- the loader is the host: its log is this file
    std::fputs(line.c_str(), The().log);
    std::fflush(The().log);
  } catch (...) {  // NOLINT(bugprone-empty-catch) -- the line is lost
  }
}

template <class... Args>
void Logf(std::string_view level, std::format_string<Args...> format, Args&&... args) {
  Log(level, "loader", std::format(format, std::forward<Args>(args)...));
}

// --- what the loader gives the mod (gml_mod_host) ---

void HostLog(void* /*ctx*/, gml_mod_log_level level, const char* message) noexcept {
  const char* name = "ERROR";
  switch (level) {
    case GML_MOD_LOG_DEBUG:
      name = "DEBUG";
      break;
    case GML_MOD_LOG_INFO:
      name = "INFO";
      break;
    case GML_MOD_LOG_WARN:
      name = "WARN";
      break;
    default:
      break;
  }
  Log(name, "mod", message != nullptr ? message : "");
}

int HostHook(void* /*ctx*/, void* target, void* detour, void** original) noexcept {
  if (target == nullptr || detour == nullptr || original == nullptr) return -1;
  try {
    auto added = The().hooks.Add(target, detour, original);
    if (added) return 0;
    Logf("ERROR", "hook at {} failed: {}", target, added.error());
  } catch (...) {  // NOLINT(bugprone-empty-catch) -- refused below
  }
  return -1;
}

int HostUnhook(void* /*ctx*/, void* target) noexcept {
  try {
    return The().hooks.Remove(target) == gml::host::HookSet::Removed::kRemoved ? 0 : -1;
  } catch (...) {
    return -1;
  }
}

void* HostState(void* /*ctx*/, const char* name, size_t size) noexcept {
  if (name == nullptr || size == 0) return nullptr;
  try {
    const std::scoped_lock lock(The().state_mutex);
    auto [it, made] = The().blocks.try_emplace(name, Block{.data = nullptr, .size = size});
    if (made) {
      // Zero-filled and never freed, like the hot-reload host's blocks.
      it->second.data = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    }
    return it->second.size == size ? it->second.data : nullptr;
  } catch (...) {
    return nullptr;
  }
}

// A release has no commands: the handler is accepted and never called.
void HostSetCommandHandler(void* /*ctx*/, gml_mod_command_fn /*handler*/, void* /*user*/) noexcept {
}

// --- startup ---

// gml_mod_init under SEH, as the hot-reload host calls it: a crash in the mod's init is reported
// instead of ending the game. No C++ objects here (SEH and unwinding don't mix).
bool CallInit(const gml_mod_host* host, int* result, DWORD* exception) noexcept {
  __try {
    *result = gml_mod_init(host);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {  // NOLINT(whitespace/parens) -- clang-format spaces it
    *exception = GetExceptionCode();
    return false;
  }
}

// What the loader found at startup, for start_policy.h.
cvap::loader::StartChecks Check() {
  cvap::loader::StartChecks checks;
  // One mod per process: a second copy of this DLL (under another name) refuses. The handle is
  // kept for the life of the process.
  const std::wstring name = std::format(L"Local\\code-vein-ap-loader-{}", GetCurrentProcessId());
  if (CreateMutexW(nullptr, FALSE, name.c_str()) == nullptr) {
    checks.mutex = cvap::loader::Mutex::kFailed;
    checks.mutex_error = std::format("error {}", GetLastError());
  } else {
    checks.mutex = GetLastError() == ERROR_ALREADY_EXISTS ? cvap::loader::Mutex::kExists
                                                          : cvap::loader::Mutex::kCreated;
  }
  for (const std::string& file : cvap::loader::DevelopmentFiles()) {
    std::error_code error;
    const bool present = std::filesystem::exists(The().win64 / file, error);
    checks.development.push_back(
        {.name = file, .present = present, .error = error ? error.message() : std::string()});
  }
  return checks;
}

// The loader's events, each one exact line, so the smoke test can count them per process.
void Start() {
  std::array<wchar_t, MAX_PATH> path{};
  const DWORD length = GetModuleFileNameW(The().self, path.data(), MAX_PATH);
  if (length == 0 || length >= MAX_PATH) return;  // no folder, so no log: the mod doesn't start
  The().win64 = std::filesystem::path(path.data()).parent_path();
  const std::filesystem::path folder = The().win64 / "code-vein-ap";
  std::error_code error;
  std::filesystem::create_directories(folder, error);

  const std::string refusal = cvap::loader::Refusal(Check());
  {
    // The first copy starts a new log; a refused copy adds its lines to it. Without a log the mod
    // still starts: the log is diagnostics, the title indicator is the player's.
    const std::scoped_lock lock(The().log_mutex);
    The().log =
        _wfsopen((folder / "code-vein-ap.log").c_str(), refusal.empty() ? L"w" : L"a", _SH_DENYNO);
  }
  Log("INFO", "loader", "loader thread started");
  if (!refusal.empty()) {
    Log("ERROR", "loader", refusal);
    return;
  }

  The().host =
      gml_mod_host{GML_MOD_ABI_VERSION,  0, nullptr, HostLog, HostHook, HostUnhook, HostState,
                   HostSetCommandHandler};
  int result = 0;
  DWORD exception = 0;
  const bool returned = CallInit(&The().host, &result, &exception);
  if (returned && result == 0) {
    Log("INFO", "loader", "mod init returned 0");
    return;
  }
  // As the hot-reload host does: the mod's hooks go, its code stays mapped (its threads may run).
  const auto cleared = The().hooks.Clear();
  if (!returned) {
    Logf("ERROR", "mod init crashed (exception {:#010x})", exception);
  } else {
    Logf("ERROR", "mod init returned {}", result);
  }
  Logf("INFO", "removed {} hooks, {} stuck", cleared.removed, cleared.stuck.size());
}

// `module` is this DLL, from DllMain.
DWORD WINAPI StartupThread(LPVOID module) noexcept {
  try {
    The().self = static_cast<HMODULE>(module);
    loader_made.store(true, std::memory_order_release);
    Start();
  } catch (const std::exception& e) {
    Log("ERROR", "loader", e.what());
  } catch (...) {
    Log("ERROR", "loader", "startup failed with an exception that isn't a std::exception");
  }
  return 0;
}

}  // namespace

// NOLINTNEXTLINE(misc-use-internal-linkage,readability-identifier-naming) -- the loader's entry
BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID /*reserved*/) noexcept {
  if (reason != DLL_PROCESS_ATTACH) return TRUE;  // DLL_PROCESS_DETACH: see the top of the file
  // Nothing here allocates or throws: the loader's state is made on the startup thread.
  DisableThreadLibraryCalls(module);
  // Pinned first: FreeLibrary must never unmap the mod's code, which its hooks and threads run, so
  // without the pin no thread starts (the top of the file).
  std::array<wchar_t, MAX_PATH> path{};
  const DWORD length = GetModuleFileNameW(module, path.data(), MAX_PATH);
  HMODULE pinned = nullptr;
  if (length == 0 || length >= MAX_PATH ||
      GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN, path.data(), &pinned) == 0) {
    return TRUE;
  }
  // A raw thread, not a jthread: it is never joined (nothing at detach, the DLL is never
  // unloaded), it must not throw under the loader lock, and its handle is closed at once. Without
  // it nothing starts and nothing is logged: no log beside the DLL says so.
  // NOLINTNEXTLINE(bugprone-unsafe-functions) -- it ends on its own; the process outlives it
  if (HANDLE thread = CreateThread(nullptr, 0, StartupThread, module, 0, nullptr)) {
    CloseHandle(thread);
  }
  return TRUE;
}
