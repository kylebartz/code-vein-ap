// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "support/fake_host.h"

#include <cstddef>
#include <string>
#include <vector>

#include "gml/mod.h"
#include "gml/mod.hpp"

namespace cvap::test {

namespace {

void Log(void* /*ctx*/, gml_mod_log_level level, const char* message) {
  Logged().push_back(std::string(level == GML_MOD_LOG_ERROR ? "error: " : "info: ") + message);
}

// The host's other functions: the tests install no hooks and keep no reload state.
int Hook(void* /*ctx*/, void* /*target*/, void* /*detour*/, void** /*original*/) { return 1; }
int Unhook(void* /*ctx*/, void* /*target*/) { return 1; }
void* State(void* /*ctx*/, const char* /*name*/, std::size_t /*size*/) { return nullptr; }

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

  gml::mod::detail::instance = gml::mod::Host(raw);
  Logged().clear();
}

}  // namespace cvap::test
