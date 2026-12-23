#include "support/fake_host.hpp"

#include <cstddef>
#include <string>
#include <vector>

#include <gml/mod.h>
#include <gml/mod.hpp>

namespace cvap::test {

namespace {

void log(void* /*ctx*/, gml_mod_log_level level, const char* message) {
  logged().push_back(std::string(level == GML_MOD_LOG_ERROR ? "error: " : "info: ") + message);
}

// The host's other functions: the tests install no hooks and keep no reload state.
int hook(void* /*ctx*/, void* /*target*/, void* /*detour*/, void** /*original*/) { return 1; }
int unhook(void* /*ctx*/, void* /*target*/) { return 1; }
void* state(void* /*ctx*/, const char* /*name*/, std::size_t /*size*/) { return nullptr; }

// Installed before main runs, so every test starts with it.
const bool kInstalled = [] {
  use_fake_host();
  return true;
}();

}  // namespace

std::vector<std::string>& logged() {
  static std::vector<std::string> lines;
  return lines;
}

void use_fake_host() {
  gml_mod_host raw{};
  raw.abi_version = GML_MOD_ABI_VERSION;
  raw.log = &log;
  raw.hook = &hook;
  raw.unhook = &unhook;
  raw.state = &state;

  gml::mod::detail::instance = gml::mod::Host(raw);
  logged().clear();
}

}  // namespace cvap::test
