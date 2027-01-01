// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The loader's start policy (src/loader/start_policy.h). The expectations are the issue's (#139):
// one mod per process, never beside a development install, and the mod's code never unmapped;
// a check that can't be made refuses.
#include "loader/start_policy.h"

#include <cstddef>
#include <string>

#include "doctest/doctest.h"

namespace cvap::loader {

namespace {

// Every check passed: the mod may start.
StartChecks Clear() {
  StartChecks checks;
  checks.mutex = Mutex::kCreated;
  for (const std::string& name : DevelopmentFiles()) {
    checks.development.push_back({.name = name, .present = false, .error = {}});
  }
  return checks;
}

}  // namespace

TEST_CASE("the loader starts the mod only when every check passed") {
  CHECK_EQ(Refusal(Clear()), "");
}

TEST_CASE("both development files are checked") {
  CHECK_EQ(DevelopmentFiles().size(), 2);
  CHECK_EQ(DevelopmentFiles()[0], "scripts/code-vein-ap.dll");
  CHECK_EQ(DevelopmentFiles()[1], "scripts/hot-reload-host.asi");
}

TEST_CASE("an unpinned loader refuses, before any other check") {
  StartChecks checks = Clear();
  checks.pin_error = "error 87";
  checks.mutex = Mutex::kExists;
  checks.development[0].present = true;
  CHECK_EQ(Refusal(checks), "refused: the loader could not pin itself (error 87)");
}

TEST_CASE("a second copy in the process refuses") {
  StartChecks checks = Clear();
  checks.mutex = Mutex::kExists;
  CHECK_EQ(Refusal(checks), "refused: another copy of the loader owns this process");
}

TEST_CASE("a mutex that can't be made refuses") {
  StartChecks checks = Clear();
  checks.mutex = Mutex::kFailed;
  checks.mutex_error = "error 5";
  CHECK_EQ(Refusal(checks), "refused: cannot make the process's loader mutex (error 5)");
}

TEST_CASE("either development file refuses") {
  for (size_t i = 0; i < 2; ++i) {
    StartChecks checks = Clear();
    checks.development[i].present = true;
    CHECK_EQ(Refusal(checks), "refused: a development install is present (" +
                                  DevelopmentFiles()[i] + "): remove it, then restart");
  }
}

TEST_CASE("a development file that can't be checked refuses, even if it reads absent") {
  StartChecks checks = Clear();
  checks.development[1].error = "Access is denied.";
  CHECK_EQ(Refusal(checks),
           "refused: cannot check for a development install at scripts/hot-reload-host.asi "
           "(Access is denied.)");
}

TEST_CASE("no refusal reads as a start") {
  StartChecks unpinned = Clear();
  unpinned.pin_error = "x";
  StartChecks duplicate = Clear();
  duplicate.mutex = Mutex::kExists;
  StartChecks development = Clear();
  development.development[0].present = true;
  for (const StartChecks& checks : {unpinned, duplicate, development}) {
    const std::string refusal = Refusal(checks);
    CHECK(refusal.starts_with("refused: "));
    CHECK(refusal.find("mod init") == std::string::npos);  // the smoke test's start event
  }
}

}  // namespace cvap::loader
