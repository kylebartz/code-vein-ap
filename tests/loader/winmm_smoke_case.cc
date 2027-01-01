// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// winmm-smoke-case.exe: one case of the Windows smoke test, run by winmm-smoke.exe (winmm_smoke.cc)
// in a new folder holding only it, the candidate's winmm.dll and the case's own fixtures. Like the
// game, it imports timeGetDevCaps, timeGetTime and timeBeginPeriod from winmm.dll by name, so
// Windows loads the candidate beside it at startup. It waits for its own process's loader outcome
// in the log; the runner judges the log once it has exited.
//
//   forward      the game's three calls, and every export resolved into the system's winmm.dll
//   duplicate    then a second copy (winmm-copy.dll) loaded and freed: it must stay mapped
//   idle         only waits for the outcome (a refusal case)
//   early-exit   ExitProcess(7) at once, while the loader may still be starting
//
// Exit codes: 0 done, 3 no outcome in the log in time, 4 a check failed (printed), 2 bad usage.
#include <windows.h>
#include <mmsystem.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "loader/smoke_log.h"

namespace fs = std::filesystem;

namespace {

// The SDK's WinMM.Lib exports this many names (src/loader/winmm.def).
constexpr size_t kWinmmExports = 179;
constexpr auto kOutcomeWait = std::chrono::seconds(10);

fs::path ExeFolder() {
  std::array<wchar_t, MAX_PATH> path{};
  GetModuleFileNameW(nullptr, path.data(), MAX_PATH);
  return fs::path(path.data()).parent_path();
}

cvap::smoke::Log ReadLog() {
  std::ifstream in(ExeFolder() / "code-vein-ap" / "code-vein-ap.log", std::ios::binary);
  const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  return cvap::smoke::ParseLog(text);
}

// This process's loader outcomes so far: a start or a refusal ("mod init ..." or "refused: ...").
size_t Outcomes() {
  const cvap::smoke::Log log = ReadLog();
  const auto pid = static_cast<uint32_t>(GetCurrentProcessId());
  return cvap::smoke::CountPrefix(log, pid, "loader", "mod init ") +
         cvap::smoke::CountPrefix(log, pid, "loader", "refused: ");
}

bool WaitForOutcomes(size_t count) {
  const auto end = std::chrono::steady_clock::now() + kOutcomeWait;
  while (std::chrono::steady_clock::now() < end) {
    if (Outcomes() >= count) return true;
    // NOLINTNEXTLINE(bugprone-unsafe-functions) -- polling a file another thread writes
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return false;
}

int Fail(const std::string& why) {
  std::println("{}", why);
  return 4;
}

// The file behind a path, as (volume, index), to compare two paths to one file.
bool SameFile(const fs::path& a, const fs::path& b) {
  auto id = [](const fs::path& path, BY_HANDLE_FILE_INFORMATION* info) {
    constexpr DWORD kShare = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    // NOLINTNEXTLINE(bugprone-unsafe-functions) -- a test comparing two files' identities
    HANDLE file = CreateFileW(path.c_str(), 0, kShare, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    const bool ok = GetFileInformationByHandle(file, info) != 0;
    CloseHandle(file);
    return ok;
  };
  BY_HANDLE_FILE_INFORMATION x{};
  BY_HANDLE_FILE_INFORMATION y{};
  return id(a, &x) && id(b, &y) && x.dwVolumeSerialNumber == y.dwVolumeSerialNumber &&
         x.nFileIndexHigh == y.nFileIndexHigh && x.nFileIndexLow == y.nFileIndexLow;
}

fs::path ModulePath(HMODULE module) {
  std::array<wchar_t, MAX_PATH> path{};
  const DWORD length = GetModuleFileNameW(module, path.data(), MAX_PATH);
  return length == 0 || length >= MAX_PATH ? fs::path() : fs::path(path.data());
}

// A T at `rva` in a mapped image.
template <typename T>
const T* At(HMODULE module, uintptr_t rva) {
  // Reading a mapped image.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr) -- a PE
  return reinterpret_cast<const T*>(reinterpret_cast<uintptr_t>(module) + rva);
}

// The names a loaded module exports, from its export directory.
std::vector<std::string> ExportNames(HMODULE module) {
  const auto* nt = At<IMAGE_NT_HEADERS64>(
      module, static_cast<uintptr_t>(At<IMAGE_DOS_HEADER>(module, 0)->e_lfanew));
  const auto& entry = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
  const auto* exports = At<IMAGE_EXPORT_DIRECTORY>(module, entry.VirtualAddress);
  std::vector<std::string> out;
  for (DWORD i = 0; i < exports->NumberOfNames; ++i) {
    const DWORD name = *At<DWORD>(module, exports->AddressOfNames + (4 * uintptr_t{i}));
    out.emplace_back(At<char>(module, name));
  }
  return out;
}

// The expectations come from Windows, not from the candidate: each forwarded export must resolve
// into the same file as the system folder's winmm.dll, and the calls the game makes must succeed.
int Forward() {
  // By full path: a bare "winmm.dll" could name the system's copy, were both loaded.
  const fs::path candidate = ExeFolder() / "winmm.dll";
  HMODULE ours = GetModuleHandleW(candidate.c_str());
  if (ours == nullptr || !SameFile(ModulePath(ours), candidate)) {
    return Fail("the winmm.dll Windows loaded isn't the candidate beside the exe");
  }
  std::array<wchar_t, MAX_PATH> system{};
  const UINT length = GetSystemDirectoryW(system.data(), MAX_PATH);
  if (length == 0 || length >= MAX_PATH) return Fail("no system folder");
  const fs::path system_winmm = fs::path(system.data()) / "winmm.dll";

  TIMECAPS caps{};
  if (timeGetDevCaps(&caps, sizeof(caps)) != TIMERR_NOERROR || caps.wPeriodMin == 0) {
    return Fail("timeGetDevCaps failed");
  }
  if (timeBeginPeriod(1) != TIMERR_NOERROR) return Fail("timeBeginPeriod(1) failed");
  const DWORD before = timeGetTime();
  Sleep(50);  // NOLINT(bugprone-unsafe-functions) -- the time timeGetTime must measure
  const DWORD elapsed = timeGetTime() - before;
  if (timeEndPeriod(1) != TIMERR_NOERROR) return Fail("timeEndPeriod(1) failed");
  if (elapsed < 40 || elapsed > 1000) return Fail("timeGetTime moved " + std::to_string(elapsed));

  size_t forwarded = 0;
  for (const std::string& name : ExportNames(ours)) {
    if (name == "gml_mod_init" || name == "gml_mod_shutdown") continue;  // the mod's contract
    FARPROC proc = GetProcAddress(ours, name.c_str());
    HMODULE target = nullptr;
    if (proc == nullptr ||
        GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- the API's
            reinterpret_cast<LPCWSTR>(proc), &target) == 0) {
      return Fail(name + " doesn't resolve");
    }
    if (target == ours || !SameFile(ModulePath(target), system_winmm)) {
      return Fail(name + " resolves into " + ModulePath(target).string() + ", not the system's");
    }
    ++forwarded;
  }
  if (forwarded != kWinmmExports) {
    return Fail("forwards " + std::to_string(forwarded) + " exports, not " +
                std::to_string(kWinmmExports));
  }
  return WaitForOutcomes(1) ? 0 : 3;
}

// A second copy in the process refuses, and FreeLibrary doesn't unmap it (pinned).
int Duplicate() {
  if (!WaitForOutcomes(1)) return 3;
  const fs::path copy_path = ExeFolder() / "winmm-copy.dll";
  HMODULE copy = LoadLibraryW(copy_path.c_str());
  if (copy == nullptr) return Fail("winmm-copy.dll didn't load");
  if (!WaitForOutcomes(2)) return 3;
  FreeLibrary(copy);
  if (GetModuleHandleW(copy_path.c_str()) == nullptr) return Fail("FreeLibrary unmapped the copy");
  return 0;
}

}  // namespace

// NOLINTNEXTLINE(readability-identifier-naming,misc-use-internal-linkage) -- the entry point
int wmain(int argc, wchar_t** argv) {
  const std::span<wchar_t*> arguments(argv, static_cast<size_t>(argc));
  const std::wstring_view mode = arguments.size() > 1 ? arguments[1] : L"";
  if (mode == L"forward") return Forward();
  if (mode == L"duplicate") return Duplicate();
  if (mode == L"idle") return WaitForOutcomes(1) ? 0 : 3;
  if (mode == L"early-exit") ExitProcess(7);
  return 2;
}
