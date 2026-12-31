// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "support/fake_host.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "gml/mod.h"
#include "gml/mod_abi.h"

namespace cvap::test {

namespace {

void Log(void* /*ctx*/, gml_mod_log_level level, const char* message) {
  Logged().push_back(std::string(level == GML_MOD_LOG_ERROR ? "error: " : "info: ") + message);
}

bool accept_hooks = false;
std::vector<FakeHook>& AcceptedHooks() {
  static std::vector<FakeHook> hooks;
  return hooks;
}

// gml_mod_host's hook: 0 for success.
int Hook(void* /*ctx*/, void* target, void* detour, void** original) {
  if (!accept_hooks) return 1;
  AcceptedHooks().push_back({.target = target, .detour = detour});
  *original = target;
  return 0;
}
int Unhook(void* /*ctx*/, void* /*target*/) { return 1; }

// Only the development cursor test needs a host-owned block. The game caches the
// first result across ticks, so its address must remain stable across fixtures.
void* State(void* /*ctx*/, const char* name, std::size_t size) {
  if (std::string_view(name) != "cvap.inventory-cursor.v1") return nullptr;
  static std::vector<std::byte> storage(size);
  return size == storage.size() ? storage.data() : nullptr;
}

// Installed before main runs, so every test starts with it.
const bool kInstalled = [] {
  UseFakeHost();
  return true;
}();

}  // namespace

std::vector<std::string>& Logged() {
  static std::vector<std::string> lines;
  return lines;
}

void UseFakeHost() {
  gml_mod_host raw{};
  raw.abi_version = GML_MOD_ABI_VERSION;
  raw.log = &Log;
  raw.hook = &Hook;
  raw.unhook = &Unhook;
  raw.state = &State;

  gml::mod::CurrentHost() = gml::mod::Host(raw);
  Logged().clear();
  accept_hooks = false;
  AcceptedHooks().clear();
}

void AcceptHooks() { accept_hooks = true; }
const std::vector<FakeHook>& Hooks() { return AcceptedHooks(); }

}  // namespace cvap::test
