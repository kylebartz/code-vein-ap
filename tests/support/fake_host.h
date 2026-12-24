// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// A host for the tests: what the mod logs goes into a list the test can read
// (gml::mod::CurrentHost() is this host in every test program).
#ifndef TESTS_SUPPORT_FAKE_HOST_H_
#define TESTS_SUPPORT_FAKE_HOST_H_

#include <string>
#include <vector>

namespace cvap::test {

// The lines logged since the last clear, as "info: …" or "error: …".
std::vector<std::string>& Logged();

// Puts the fake host in place (main does, before any test) and forgets the log and the hooks. It
// refuses hooks until AcceptHooks.
void UseFakeHost();

// A hook the fake host accepted: nothing is patched; the original it hands back is the target
// itself, so a test calls the detour and the detour calls the target.
struct FakeHook {
  void* target;
  void* detour;
};
// From now until UseFakeHost, hooks are accepted and listed here.
void AcceptHooks();
[[nodiscard]] const std::vector<FakeHook>& Hooks();

}  // namespace cvap::test

#endif  // TESTS_SUPPORT_FAKE_HOST_H_
