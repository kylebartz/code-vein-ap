#include "dev/diagnostics.hpp"

#include <windows.h>
#include <dbghelp.h>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <system_error>
#include <thread>

#include <gml/mod.hpp>

#include "base/entry.hpp"
#include "base/memory.hpp"
#include "base/win32.hpp"
#include "ue/game_thread.hpp"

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
void unwind(CONTEXT context, Stack& stack) {
  for (stack.count = 0; stack.count < kMaxFrames && context.Rip != 0; ++stack.count) {
    stack.frames[stack.count] = context.Rip;
    DWORD64 base = 0;
    PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &base, nullptr);
    if (function != nullptr) {
      void* handler_data = nullptr;  // NOLINT(misc-const-correctness) -- an out-parameter
      DWORD64 establisher = 0;
      RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, context.Rip, function, &context, &handler_data,
                       &establisher, nullptr);
    } else {
      const std::optional<DWORD64> return_address = memory::try_read<DWORD64>(context.Rsp);
      if (!return_address) break;
      context.Rip = *return_address;
      context.Rsp += 8;
    }
  }
}

// module+offset (address), for the log.
std::string where(Address address) {
  HMODULE module = nullptr;
  std::array<char, MAX_PATH + 64> text{};
  if (GetModuleHandleExW(
          GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
          memory::pointer<const wchar_t>(address), &module) != 0) {
    std::array<wchar_t, MAX_PATH> path{};
    const DWORD n = GetModuleFileNameW(module, path.data(), MAX_PATH);
    const std::wstring file =
        std::filesystem::path(std::wstring(path.data(), n)).filename().wstring();
    std::snprintf(text.data(), text.size(), "%ls+0x%llX (%p)", file.c_str(),
                  static_cast<unsigned long long>(address - memory::address(module)),
                  memory::pointer(address));
  } else {
    std::snprintf(text.data(), text.size(), "%p", memory::pointer(address));
  }
  return text.data();
}

void log_stack(const gml::mod::Host& host, const Stack& stack) {
  for (std::size_t i = 0; i < stack.count; ++i) {
    host.error("  #%02zu %s", i, where(stack.frames[i]).c_str());
  }
}

std::filesystem::path dump_folder() {
  std::array<wchar_t, MAX_PATH> exe{};
  const DWORD n = GetModuleFileNameW(nullptr, exe.data(), MAX_PATH);
  // The stage's scripts folder, where the host and its log are (CMakeLists.txt, scripts_dir).
  return std::filesystem::path(std::wstring(exe.data(), n)).parent_path() / "scripts" /
         "code-vein-ap-dumps";
}

// A minidump of the whole process (threads, their stacks, the modules), or "" on failure.
std::string write_minidump(const char* reason) {
  std::error_code ec;
  const std::filesystem::path folder = dump_folder();
  std::filesystem::create_directories(folder, ec);

  SYSTEMTIME t;
  GetLocalTime(&t);
  std::array<wchar_t, 96> name{};
  std::swprintf(name.data(), name.size(), L"%04u%02u%02u-%02u%02u%02u-%S.dmp", t.wYear, t.wMonth,
                t.wDay, t.wHour, t.wMinute, t.wSecond, reason);
  const std::filesystem::path path = folder / name.data();

  const win32::Handle file(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                       FILE_ATTRIBUTE_NORMAL, nullptr));
  if (!file) return {};

  const auto type =
      static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules |
                                 MiniDumpWithIndirectlyReferencedMemory);
  const BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file.get(), type,
                                    nullptr, nullptr, nullptr);
  return ok != 0 ? path.string() : std::string();
}

// --- the watchdog ---

std::jthread watchdog;
std::mutex mutex;
std::condition_variable_any wake;

// The game thread's stack, read while it is suspended.
bool game_thread_stack(Stack& stack) {
  const win32::Handle thread(
      OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE,
                 ue::game_thread_id()));
  if (!thread || SuspendThread(thread.get()) == static_cast<DWORD>(-1)) return false;
  const win32::ScopeExit resume([&] { ResumeThread(thread.get()); });

  CONTEXT context{};
  context.ContextFlags = CONTEXT_FULL;
  if (GetThreadContext(thread.get(), &context) == 0) return false;
  unwind(context, stack);
  return true;
}

void watch(const std::stop_token& stop) {
  const gml::mod::Host* host = &gml::mod::host();
  using Clock = std::chrono::steady_clock;
  std::uint64_t last = ue::tick_count();
  Clock::time_point last_change = Clock::now();
  bool stalled = false;
  std::unique_lock lock(mutex);

  while (!wake.wait_for(lock, stop, std::chrono::milliseconds(500), [] { return false; }) &&
         !stop.stop_requested()) {
    const std::uint64_t now_ticks = ue::tick_count();
    const Clock::time_point now = Clock::now();

    if (now_ticks != last) {
      if (stalled) {
        const auto s = std::chrono::duration_cast<std::chrono::seconds>(now - last_change).count();
        host->info("watchdog: the game thread ticks again, after %lld s",
                   static_cast<long long>(s));
      }
      last = now_ticks;
      last_change = now;
      stalled = false;
      continue;
    }

    if (stalled || !ue::ticked() || now - last_change < std::chrono::seconds(kStallSeconds)) {
      continue;
    }

    stalled = true;  // once per stall
    lock.unlock();
    Stack stack;
    if (game_thread_stack(stack)) {
      host->error("watchdog: the game thread (%lu) hasn't ticked for %d s; its stack:",
                  ue::game_thread_id(), kStallSeconds);
      log_stack(*host, stack);
    } else {
      host->error("watchdog: the game thread hasn't ticked for %d s (its stack couldn't be read)",
                  kStallSeconds);
    }

    const std::string dump = write_minidump("stall");
    if (dump.empty()) {
      host->error("watchdog: writing a minidump failed (error %lu)", GetLastError());
    } else {
      host->error("watchdog: minidump written to %s", dump.c_str());
    }
    lock.lock();
  }
}

// --- the exception handler ---

void* handler = nullptr;
std::atomic<int> in_handler{0};
std::atomic<int> logged{0};

bool crash_like(DWORD code) {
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

void log_exception(const EXCEPTION_POINTERS& info) {
  const EXCEPTION_RECORD* record = info.ExceptionRecord;
  // A stack overflow leaves too little stack to format a log line: only count it.
  if (crash_like(record->ExceptionCode) && logged++ < kMaxExceptionLogs &&
      record->ExceptionCode != EXCEPTION_STACK_OVERFLOW) {
    const gml::mod::Host& host = gml::mod::host();
    const Address address = memory::address(record->ExceptionAddress);
    if (record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record->NumberParameters >= 2) {
      host.error("exception 0x%08lX (access violation, %s %p) at %s on thread %lu%s; its stack:",
                 record->ExceptionCode,
                 record->ExceptionInformation[0] == 1 ? "writing" : "reading",
                 memory::pointer(record->ExceptionInformation[1]), where(address).c_str(),
                 GetCurrentThreadId(),
                 GetCurrentThreadId() == ue::game_thread_id() ? " (the game thread)" : "");
    } else {
      host.error("exception 0x%08lX at %s on thread %lu; its stack:", record->ExceptionCode,
                 where(address).c_str(), GetCurrentThreadId());
    }

    Stack stack;
    unwind(*info.ContextRecord, stack);
    log_stack(host, stack);
    host.error(
        "(first-chance: if nothing handles it, the game crashes and UE writes the minidump "
        "to its Saved/Crashes folder)");
  }
}

// Logs, and leaves the exception to the game's handlers.
LONG CALLBACK on_exception(EXCEPTION_POINTERS* info) noexcept {
  ++in_handler;
  entry::run("exception log", [info] { log_exception(*info); });
  --in_handler;
  return EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

void start_diagnostics(const gml::mod::Host& host) {
  logged = 0;
  watchdog = std::jthread(
      [](const std::stop_token& stop) noexcept { entry::run("watchdog", [&] { watch(stop); }); });
  handler = AddVectoredExceptionHandler(0, &on_exception);  // last: after the game's own

  host.info("diagnostics: freeze watchdog (%d s) and exception log on; dumps go to %s",
            kStallSeconds, dump_folder().string().c_str());
}

void stop_diagnostics() {
  if (handler != nullptr) {
    RemoveVectoredExceptionHandler(handler);
    handler = nullptr;
  }

  // A handler call already in progress finishes before the mod's code goes away.
  while (in_handler != 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));

  watchdog.request_stop();
  if (watchdog.joinable()) watchdog.join();
}

}  // namespace cvap::dev
