// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "base/entry.h"

#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "doctest/doctest.h"
#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"
#include "support/fake_host.h"

namespace cvap {

namespace {

// A Reply that appends to `text`.
struct Collected {
  std::string text;
  gml::mod::Reply Reply() {
    return {[](void* ctx, const char* part) { static_cast<Collected*>(ctx)->text += part; }, this};
  }
};

Result<bool> Known(std::string_view line, const gml::mod::Reply& reply) {
  if (line == "fails") return Fail("it failed");
  if (line == "throws") throw std::runtime_error("thrown");
  if (line != "ok") return false;
  reply.Text("done\n");
  return true;
}

void Observe(int /*value*/) {}

Result<bool> Allow(const int* state) { return *state == 0; }
void Original(int* state) { *state = 1; }
void Completed(int* state) {
  CHECK_EQ(*state, 1);
  *state = 2;
}

}  // namespace

TEST_CASE("run logs a failure once, with what failed") {
  test::UseFakeHost();
  CHECK(entry::Run("init", [] { return Result<void>(); }));
  CHECK(test::Logged().empty());
  CHECK_FALSE(entry::Run("init", []() -> Result<void> { return Fail("no engine"); }));
  CHECK_EQ(test::Logged(), std::vector<std::string>{"error: init: no engine"});
}

TEST_CASE("run stops an exception and logs it") {
  test::UseFakeHost();
  CHECK_FALSE(entry::Run("watchdog", [] { throw std::runtime_error("bad"); }));
  CHECK_FALSE(entry::Run("watchdog", [] { throw 3; }));
  REQUIRE_EQ(test::Logged().size(), 2);
  CHECK_EQ(test::Logged()[0], "error: watchdog: bad");
  CHECK_EQ(test::Logged()[1], "error: watchdog: an exception that isn't a std::exception");
}

TEST_CASE("a command handler replies its error, and says whether it knew the command") {
  test::UseFakeHost();
  const auto handler = &entry::Command<&Known>;

  Collected ok;
  CHECK(handler("ok", ok.Reply()));
  CHECK_EQ(ok.text, "done\n");

  Collected failed;
  CHECK(handler("fails", failed.Reply()));
  CHECK_EQ(failed.text, "error: it failed\n");

  Collected unknown;
  CHECK_FALSE(handler("other", unknown.Reply()));
  CHECK(unknown.text.empty());

  Collected thrown;
  CHECK(handler("throws", thrown.Reply()));
  CHECK_EQ(thrown.text, "error: the command failed (see `log`)\n");
  CHECK_EQ(test::Logged(), std::vector<std::string>{"error: command: thrown"});
}

TEST_CASE("a hook the host refuses is an error, and stays uninstalled") {
  test::UseFakeHost();  // its Hook() refuses
  using Hook = entry::Hook<int (*)(int), &Observe>;
  const Result<void> installed = Hook::Install(gml::mod::CurrentHost(), 0x1000);
  REQUIRE_FALSE(installed);
  CHECK_EQ(installed.error().message, "hooking 0000000000001000 failed");
  CHECK_EQ(Hook::Target(), 0);
}

TEST_CASE("a guarded hook observes completion only after the native call runs") {
  test::UseFakeHost();
  test::AcceptHooks();
  using Hook = entry::Hook<void (*)(int*), &Allow, false, true, &Completed>;
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- native test target.
  const auto target = reinterpret_cast<memory::Address>(&Original);
  REQUIRE(Hook::Install(gml::mod::CurrentHost(), target));
  REQUIRE_EQ(test::Hooks().size(), 1);
  const auto detour = memory::Function<Hook::Fn>(memory::AddressOf(test::Hooks().front().detour));

  int refused = -1;
  detour(&refused);
  CHECK_EQ(refused, -1);

  int allowed = 0;
  detour(&allowed);
  CHECK_EQ(allowed, 2);
  Hook::Forget();
}

}  // namespace cvap
