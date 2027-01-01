// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// winmm-smoke.exe: the release candidate's winmm.dll (src/loader/) on Windows, outside the game
// (research/release-loader.md, "Smoke test").
//
//   winmm-smoke.exe [<case folder>]
//
// <case folder> (default: case\ beside this exe) holds winmm-smoke-case.exe and the candidate's
// winmm.dll. The runner imports no winmm.dll and refuses to run with one loaded. For each case it
// makes a new folder in a new scratch root under %TEMP% (scratch.h: never reused, nothing
// overwritten), copies the two files in with the case's own fixtures, runs the case program there
// and judges the case from its exit code and its log: exact counts of each event, for the case
// program's process alone. It prints "pass <case>" or "FAIL <case>: why", then removes only what
// it made, and exits 1 on any failure.
//
// "mod init returned 0" is not game readiness: the mod's OnInit returns true even when its Start
// fails, and outside the game Start always fails (no supported build). The runner reports that
// result on its own line, "non-game", and requires it: the mod's own failure line, once.
#include <windows.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <iterator>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "loader/scratch.h"
#include "loader/smoke_log.h"

namespace fs = std::filesystem;

namespace {

using cvap::smoke::Count;
using cvap::smoke::CountPrefix;
using cvap::smoke::Scratch;

constexpr DWORD kCaseTimeoutMs = 30000;
constexpr std::string_view kStarted = "loader thread started";
constexpr std::string_view kInitReturned = "mod init returned 0";
constexpr std::string_view kDuplicate = "refused: another copy of the loader owns this process";
constexpr std::string_view kDevelopment =
    "refused: a development install is present (scripts/code-vein-ap.dll): remove it, then restart";
constexpr std::string_view kFixture = "a development-install fixture: not a DLL\n";

struct Ran {
  bool started = false;
  bool ended = false;
  DWORD code = 0;
  uint32_t pid = 0;
  cvap::smoke::Log log;
};

fs::path ExeFolder() {
  std::array<wchar_t, MAX_PATH> path{};
  const DWORD length = GetModuleFileNameW(nullptr, path.data(), MAX_PATH);
  return length == 0 || length >= MAX_PATH ? fs::path() : fs::path(path.data()).parent_path();
}

std::string ReadFile(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Runs the case program in its folder with `mode`, bounded by kCaseTimeoutMs, and reads its log.
Ran RunCase(Scratch& scratch, const std::string& name, const wchar_t* mode) {
  Ran ran;
  const fs::path folder = scratch.Root() / name;
  const fs::path exe = folder / "winmm-smoke-case.exe";
  std::wstring line = L"\"" + exe.wstring() + L"\" " + mode;
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  if (CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, folder.c_str(),
                     &startup, &process) == 0) {
    return ran;
  }
  CloseHandle(process.hThread);
  ran.started = true;
  ran.pid = process.dwProcessId;
  ran.ended = WaitForSingleObject(process.hProcess, kCaseTimeoutMs) == WAIT_OBJECT_0;
  if (!ran.ended) {
    TerminateProcess(process.hProcess, 99);
    WaitForSingleObject(process.hProcess, kCaseTimeoutMs);
  }
  GetExitCodeProcess(process.hProcess, &ran.code);
  CloseHandle(process.hProcess);

  // The loader's known outputs, now the runner's to remove: the folder first, so it goes last.
  scratch.Adopt(fs::path(name) / "code-vein-ap");
  scratch.Adopt(fs::path(name) / "code-vein-ap" / "code-vein-ap.log");
  ran.log = cvap::smoke::ParseLog(ReadFile(folder / "code-vein-ap" / "code-vein-ap.log"));
  return ran;
}

// The case's checks: each a condition and what it means when false.
class Verdict {
 public:
  explicit Verdict(std::string name) : name_(std::move(name)) {}
  void Expect(bool condition, std::string_view what) {
    if (!condition) failures_.emplace_back(what);
  }
  void ExpectCount(size_t found, size_t expected, std::string_view what) {
    if (found != expected) {
      failures_.push_back(std::format("{}: {} (expected {})", what, found, expected));
    }
  }
  [[nodiscard]] int Report() const {
    if (failures_.empty()) {
      std::println("pass {}", name_);
      return 0;
    }
    for (const std::string& failure : failures_) std::println("FAIL {}: {}", name_, failure);
    return 1;
  }

 private:
  std::string name_;
  std::vector<std::string> failures_;
};

// What every case's log must be: well formed, and written by the case's process alone.
void ExpectOwnLog(Verdict& verdict, const Ran& ran) {
  verdict.Expect(ran.started, "the case program didn't start");
  verdict.Expect(!ran.started || ran.ended, "the case program didn't exit in 30 s (terminated)");
  verdict.ExpectCount(ran.log.malformed, 0, "malformed log lines");
  verdict.ExpectCount(cvap::smoke::Foreign(ran.log, ran.pid), 0, "lines from another process");
}

// Makes the case's folder with the case program and the candidate copied in.
bool Prepare(Scratch& scratch, const fs::path& templates, const std::string& name) {
  bool ok = scratch.Dir(name).has_value();
  ok = ok &&
       scratch.Copy(templates / "winmm-smoke-case.exe", fs::path(name) / "winmm-smoke-case.exe")
           .has_value();
  ok = ok && scratch.Copy(templates / "winmm.dll", fs::path(name) / "winmm.dll").has_value();
  if (!ok) std::println("FAIL {}: couldn't prepare its folder", name);
  return ok;
}

int Forward(Scratch& scratch, const fs::path& templates) {
  if (!Prepare(scratch, templates, "forward")) return 1;
  const Ran ran = RunCase(scratch, "forward", L"forward");
  Verdict verdict("forwarding and normal quit");
  ExpectOwnLog(verdict, ran);
  verdict.ExpectCount(ran.code, 0, "exit code");
  verdict.ExpectCount(Count(ran.log, ran.pid, "loader", kStarted), 1, "loader starts");
  verdict.ExpectCount(Count(ran.log, ran.pid, "loader", kInitReturned), 1, "mod inits returned");
  verdict.ExpectCount(CountPrefix(ran.log, ran.pid, "loader", "refused: "), 0, "refusals");
  int failures = verdict.Report();

  // Outside the game the mod's Start stops at its first check, by design: init returned, the mod
  // isn't running. Required once, and reported apart from the pass.
  Verdict non_game("non-game result (init returned, mod not running)");
  non_game.ExpectCount(CountPrefix(ran.log, ran.pid, "mod", "code-vein-ap "), 1,
                       "mod loaded lines");
  non_game.Expect(cvap::smoke::ExpectedStartup(ran.log, ran.pid),
                  "expected only the unknown-build pak error");
  for (const auto& line : ran.log.lines) {
    if (line.source == "mod" && line.message.starts_with("init: ")) {
      std::println("non-game: {}", line.message);
    }
  }
  failures += non_game.Report();
  return failures;
}

int Duplicate(Scratch& scratch, const fs::path& templates) {
  if (!Prepare(scratch, templates, "duplicate") ||
      !scratch.Copy(templates / "winmm.dll", "duplicate/winmm-copy.dll")) {
    return 1;
  }
  const Ran ran = RunCase(scratch, "duplicate", L"duplicate");
  Verdict verdict("duplicate startup refused, copy stays pinned");
  ExpectOwnLog(verdict, ran);
  verdict.ExpectCount(ran.code, 0, "exit code");
  verdict.ExpectCount(Count(ran.log, ran.pid, "loader", kStarted), 2, "loader starts");
  verdict.ExpectCount(Count(ran.log, ran.pid, "loader", kInitReturned), 1, "mod inits returned");
  verdict.ExpectCount(Count(ran.log, ran.pid, "loader", kDuplicate), 1, "duplicate refusals");
  verdict.ExpectCount(CountPrefix(ran.log, ran.pid, "loader", "refused: "), 1, "refusals");
  verdict.ExpectCount(CountPrefix(ran.log, ran.pid, "mod", "code-vein-ap "), 1, "mod loads");
  verdict.Expect(cvap::smoke::ExpectedStartup(ran.log, ran.pid),
                 "expected only the unknown-build pak error");
  return verdict.Report();
}

int Development(Scratch& scratch, const fs::path& templates) {
  if (!Prepare(scratch, templates, "development") || !scratch.Dir("development/scripts") ||
      !scratch.File("development/scripts/code-vein-ap.dll", kFixture)) {
    return 1;
  }
  const Ran ran = RunCase(scratch, "development", L"idle");
  Verdict verdict("development install refused");
  ExpectOwnLog(verdict, ran);
  verdict.ExpectCount(ran.code, 0, "exit code");
  verdict.ExpectCount(Count(ran.log, ran.pid, "loader", kStarted), 1, "loader starts");
  verdict.ExpectCount(Count(ran.log, ran.pid, "loader", kDevelopment), 1, "development refusals");
  verdict.ExpectCount(CountPrefix(ran.log, ran.pid, "loader", "mod init "), 0, "mod inits");
  verdict.ExpectCount(CountPrefix(ran.log, ran.pid, "mod", ""), 0, "mod lines");
  verdict.Expect(ReadFile(scratch.Root() / "development/scripts/code-vein-ap.dll") == kFixture,
                 "the fixture changed");
  return verdict.Report();
}

int EarlyExit(Scratch& scratch, const fs::path& templates) {
  if (!Prepare(scratch, templates, "early-exit")) return 1;
  const Ran ran = RunCase(scratch, "early-exit", L"early-exit");
  Verdict verdict("early exit, bounded");
  ExpectOwnLog(verdict, ran);
  verdict.ExpectCount(ran.code, 7, "exit code");
  verdict.Expect(Count(ran.log, ran.pid, "loader", kStarted) <= 1, "more than one loader start");
  verdict.Expect(Count(ran.log, ran.pid, "loader", kInitReturned) <= 1, "more than one mod init");
  std::println("early exit reached: {} start, {} init returned",
               Count(ran.log, ran.pid, "loader", kStarted),
               Count(ran.log, ran.pid, "loader", kInitReturned));
  return verdict.Report();
}

}  // namespace

// NOLINTNEXTLINE(readability-identifier-naming,misc-use-internal-linkage) -- the entry point
int wmain(int argc, wchar_t** argv) {
  const std::span<wchar_t*> arguments(argv, static_cast<size_t>(argc));
  const fs::path templates = arguments.size() > 1 ? fs::path(arguments[1]) : ExeFolder() / "case";
  if (GetModuleHandleW(L"winmm.dll") != nullptr) {
    std::println("FAIL runner: a winmm.dll is loaded in the runner itself");
    return 1;
  }
  std::error_code error;
  const fs::path temp = fs::temp_directory_path(error);
  if (error) {
    std::println("FAIL runner: no temporary directory: {}", error.message());
    return 1;
  }
  const fs::path root =
      temp / std::format("cvap-winmm-smoke-{}-{}", GetCurrentProcessId(), GetTickCount64());
  auto scratch = Scratch::Create(root);
  if (!scratch) {
    std::println("FAIL runner: {}", scratch.error());
    return 1;
  }
  std::println("scratch: {}", root.string());

  int failures = Forward(*scratch, templates);
  failures += Duplicate(*scratch, templates);
  failures += Development(*scratch, templates);
  failures += EarlyExit(*scratch, templates);
  if (GetModuleHandleW(L"winmm.dll") != nullptr) {
    std::println("FAIL runner: a winmm.dll got loaded into the runner");
    ++failures;
  }

  const std::vector<fs::path> left = scratch->Cleanup();
  for (const fs::path& path : left) {
    std::println("left (not the runner's to remove): {}", path.string());
  }
  if (!left.empty()) ++failures;
  return failures == 0 ? 0 : 1;
}
