// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "dev/diagnostics.h"

#include <windows.h>
#include <dbghelp.h>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <format>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>

#include "gml/mod.h"

#include "base/entry.h"
#include "base/memory.h"
#include "base/win32.h"
#include "ue/game_thread.h"

namespace cvap::dev {

namespace {

using memory::Address;

constexpr std::size_t kMaxFrames = 48;
constexpr int kMaxExceptionLogs = 8;  // per load: a loop of first-chance faults stays readable

struct Stack {
  std::array<Address, kMaxFrames> frames{};
  std::size_t count = 0;
};

// Unwinds a thread's stack from a context with the images' unwind data (.pdata), no allocation:
// the thread may be suspended holding a heap lock. A frame without unwind data is taken as a
// leaf (its return address on top of the stack).
void Unwind(CONTEXT context, Stack& stack) {
  stack.count = 0;
  for (Address& frame : stack.frames) {
    if (context.Rip == 0) return;
    frame = context.Rip;
    DWORD64 base = 0;
    PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &base, nullptr);
    if (function != nullptr) {
      void* handler_data = nullptr;  // NOLINT(misc-const-correctness) -- an out-parameter
      DWORD64 establisher = 0;
      RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, context.Rip, function, &context, &handler_data,
                       &establisher, nullptr);
    } else {
      const std::optional<DWORD64> return_address = memory::TryRead<DWORD64>(context.Rsp);
      if (!return_address) return;
      context.Rip = *return_address;
      context.Rsp += 8;
    }
    ++stack.count;
  }
}

// `text` in UTF-8, for the log (Win32 paths are UTF-16).
std::string ToUtf8(const std::wstring& text) {
  const int size = static_cast<int>(text.size());
  const int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), size, nullptr, 0, nullptr, nullptr);
  std::string out(static_cast<std::size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(), size, out.data(), n, nullptr, nullptr);
  return out;
}

// ASCII `text` as UTF-16, for a Win32 path.
std::wstring Widen(std::string_view text) { return {text.begin(), text.end()}; }

// The path of `module`'s file ("" if Windows has none).
std::wstring ModulePath(HMODULE module) {
  std::array<wchar_t, MAX_PATH> path{};
  const DWORD n = GetModuleFileNameW(module, path.data(), MAX_PATH);
  return {path.data(), n};
}

// What follows the last backslash of `path`: its file name.
std::wstring_view FileName(std::wstring_view path) {
  return path.substr(path.find_last_of(L'\\') + 1);
}

// Everything before the last backslash of `path`: the folder it is in.
std::wstring_view Folder(std::wstring_view path) {
  return path.substr(0, path.find_last_of(L'\\'));
}

// module+offset (address), for the log.
std::string Where(Address address) {
  HMODULE module = nullptr;
  if (GetModuleHandleExW(
          GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
          memory::Pointer<const wchar_t>(address), &module) == 0) {
    return std::format("{:016X}", address);
  }

  const std::string file = ToUtf8(std::wstring(FileName(ModulePath(module))));
  return std::format("{}+0x{:X} ({:016X})", file, address - memory::AddressOf(module), address);
}

void LogStack(const gml::mod::Host& host, const Stack& stack) {
  for (std::size_t i = 0; const Address frame : std::span(stack.frames).first(stack.count)) {
    host.Error("  #{:02} {}", i++, Where(frame));
  }
}

// The dumps folder, in the stage's scripts folder where the host and its log are
// (CMakeLists.txt, scripts_dir).
std::wstring DumpFolder() {
  return std::wstring(Folder(ModulePath(nullptr))) + L"\\scripts\\code-vein-ap-dumps";
}

// A minidump of the whole process (threads, their stacks, the modules), or "" on failure.
std::string WriteMinidump(const char* reason) {
  const std::wstring folder = DumpFolder();
  CreateDirectoryW(folder.c_str(), nullptr);  // fails if it exists; CreateFileW says if it's usable

  SYSTEMTIME t;
  GetLocalTime(&t);
  const std::wstring stamp = std::format(L"{:04}{:02}{:02}-{:02}{:02}{:02}", t.wYear, t.wMonth,
                                         t.wDay, t.wHour, t.wMinute, t.wSecond);
  const std::wstring path = folder + L"\\" + stamp + L"-" + Widen(reason) + L".dmp";

  const win32::Handle file(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                       FILE_ATTRIBUTE_NORMAL, nullptr));
  if (!file) return {};

  // MINIDUMP_TYPE is a flag set the Win32 API combines with |, though no enumerator holds the sum.
  constexpr int kFlags =
      MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules | MiniDumpWithIndirectlyReferencedMemory;
  // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange) -- Win32 flags, combined
  const auto type = static_cast<MINIDUMP_TYPE>(kFlags);
  const BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file.Get(), type,
                                    nullptr, nullptr, nullptr);
  return ok != 0 ? ToUtf8(path) : std::string();
}

// --- the watchdog ---

// The watchdog's objects with destructors. Google's guide allows no global that has one, so they
// are made on first use and never destroyed (one set per load of the DLL); StopDiagnostics joins
// the thread, which is all a reload needs.
struct Watchdog {
  std::jthread thread;
  std::mutex mutex;
  std::condition_variable_any wake;
};

Watchdog& TheWatchdog() {
  static Watchdog& watchdog = *new Watchdog;
  return watchdog;
}

// The game thread's stack, read while it is suspended.
bool GameThreadStack(Stack& stack) {
  const win32::Handle thread(
      OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE,
                 ue::GameThreadId()));
  if (!thread || SuspendThread(thread.Get()) == static_cast<DWORD>(-1)) return false;
  const win32::ScopeExit resume([&] { ResumeThread(thread.Get()); });

  CONTEXT context{};
  context.ContextFlags = CONTEXT_FULL;
  if (GetThreadContext(thread.Get(), &context) == 0) return false;
  Unwind(context, stack);
  return true;
}

void Watch(const std::stop_token& stop) {
  const gml::mod::Host* host = &gml::mod::CurrentHost();
  using Clock = std::chrono::steady_clock;
  uint64_t last = ue::TickCount();
  Clock::time_point last_change = Clock::now();
  bool stalled = false;
  std::unique_lock lock(TheWatchdog().mutex);

  while (!TheWatchdog().wake.wait_for(lock, stop, std::chrono::milliseconds(500), [] {
    return false;
  }) && !stop.stop_requested()) {
    const uint64_t now_ticks = ue::TickCount();
    const Clock::time_point now = Clock::now();

    if (now_ticks != last) {
      if (stalled) {
        const auto s = std::chrono::duration_cast<std::chrono::seconds>(now - last_change).count();
        host->Info("watchdog: the game thread ticks again, after {} s", s);
      }
      last = now_ticks;
      last_change = now;
      stalled = false;
      continue;
    }

    if (stalled || !ue::Ticked() || now - last_change < std::chrono::seconds(kStallSeconds)) {
      continue;
    }

    stalled = true;  // once per stall
    lock.unlock();
    Stack stack;
    if (GameThreadStack(stack)) {
      host->Error("watchdog: the game thread ({}) hasn't ticked for {} s; its stack:",
                  ue::GameThreadId(), kStallSeconds);
      LogStack(*host, stack);
    } else {
      host->Error("watchdog: the game thread hasn't ticked for {} s (its stack couldn't be read)",
                  kStallSeconds);
    }

    const std::string dump = WriteMinidump("stall");
    if (dump.empty()) {
      host->Error("watchdog: writing a minidump failed (error {})", GetLastError());
    } else {
      host->Error("watchdog: minidump written to {}", dump);
    }
    lock.lock();
  }
}

// --- the exception handler ---

void* handler = nullptr;
std::atomic<int> in_handler{0};
std::atomic<int> logged{0};

bool CrashLike(DWORD code) {
  switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_STACK_OVERFLOW:
    case EXCEPTION_IN_PAGE_ERROR:
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
      return true;
    default:
      return false;
  }
}

void LogException(const EXCEPTION_POINTERS& info) {
  const EXCEPTION_RECORD* record = info.ExceptionRecord;
  // A stack overflow leaves too little stack to format a log line: only count it.
  if (CrashLike(record->ExceptionCode) && logged++ < kMaxExceptionLogs &&
      record->ExceptionCode != EXCEPTION_STACK_OVERFLOW) {
    const gml::mod::Host& host = gml::mod::CurrentHost();
    const Address address = memory::AddressOf(record->ExceptionAddress);
    if (record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record->NumberParameters >= 2) {
      host.Error(
          "exception 0x{:08X} (access violation, {} {:016X}) at {} on thread {}{}; its stack:",
          record->ExceptionCode, record->ExceptionInformation[0] == 1 ? "writing" : "reading",
          record->ExceptionInformation[1], Where(address), GetCurrentThreadId(),
          GetCurrentThreadId() == ue::GameThreadId() ? " (the game thread)" : "");
    } else {
      host.Error("exception 0x{:08X} at {} on thread {}; its stack:", record->ExceptionCode,
                 Where(address), GetCurrentThreadId());
    }

    Stack stack;
    Unwind(*info.ContextRecord, stack);
    LogStack(host, stack);
    host.Error(
        "(first-chance: if nothing handles it, the game crashes and UE writes the minidump "
        "to its Saved/Crashes folder)");
  }
}

// Logs, and leaves the exception to the game's handlers.
LONG CALLBACK OnException(EXCEPTION_POINTERS* info) noexcept {
  ++in_handler;
  entry::Run("exception log", [info] { LogException(*info); });
  --in_handler;
  return EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

void StartDiagnostics(const gml::mod::Host& host) {
  logged = 0;
  TheWatchdog().thread = std::jthread(
      [](const std::stop_token& stop) noexcept { entry::Run("watchdog", [&] { Watch(stop); }); });
  handler = AddVectoredExceptionHandler(0, &OnException);  // last: after the game's own

  host.Info("diagnostics: freeze watchdog ({} s) and exception log on; dumps go to {}",
            kStallSeconds, ToUtf8(DumpFolder()));
}

void StopDiagnostics() {
  if (handler != nullptr) {
    RemoveVectoredExceptionHandler(handler);
    handler = nullptr;
  }

  // A handler call already in progress finishes before the mod's code goes away.
  while (in_handler != 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));

  TheWatchdog().thread.request_stop();
  if (TheWatchdog().thread.joinable()) TheWatchdog().thread.join();
}

}  // namespace cvap::dev
