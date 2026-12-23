#include "base/entry.hpp"

#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <doctest/doctest.h>
#include <gml/mod.hpp>

#include "base/error.hpp"
#include "support/fake_host.hpp"

namespace cvap {

namespace {

// A Reply that appends to `text`.
struct Collected {
  std::string text;
  gml::mod::Reply reply() {
    return {[](void* ctx, const char* part) { static_cast<Collected*>(ctx)->text += part; }, this};
  }
};

Result<bool> known(std::string_view line, const gml::mod::Reply& reply) {
  if (line == "fails") return fail("it failed");
  if (line == "throws") throw std::runtime_error("thrown");
  if (line != "ok") return false;
  reply.text("done\n");
  return true;
}

void observe(int /*value*/) {}

}  // namespace

TEST_CASE("run logs a failure once, with what failed") {
  test::use_fake_host();
  CHECK(entry::run("init", [] { return Result<void>(); }));
  CHECK(test::logged().empty());
  CHECK_FALSE(entry::run("init", []() -> Result<void> { return fail("no engine"); }));
  CHECK(test::logged() == std::vector<std::string>{"error: init: no engine"});
}

TEST_CASE("run stops an exception and logs it") {
  test::use_fake_host();
  CHECK_FALSE(entry::run("watchdog", [] { throw std::runtime_error("bad"); }));
  CHECK_FALSE(entry::run("watchdog", [] { throw 3; }));
  REQUIRE(test::logged().size() == 2);
  CHECK(test::logged()[0] == "error: watchdog: bad");
  CHECK(test::logged()[1] == "error: watchdog: an exception that isn't a std::exception");
}

TEST_CASE("a command handler replies its error, and says whether it knew the command") {
  test::use_fake_host();
  const auto handler = &entry::command<&known>;

  Collected ok;
  CHECK(handler("ok", ok.reply()));
  CHECK(ok.text == "done\n");

  Collected failed;
  CHECK(handler("fails", failed.reply()));
  CHECK(failed.text == "error: it failed\n");

  Collected unknown;
  CHECK_FALSE(handler("other", unknown.reply()));
  CHECK(unknown.text.empty());

  Collected thrown;
  CHECK(handler("throws", thrown.reply()));
  CHECK(thrown.text == "error: the command failed (see `log`)\n");
  CHECK(test::logged() == std::vector<std::string>{"error: command: thrown"});
}

TEST_CASE("a hook the host refuses is an error, and stays uninstalled") {
  test::use_fake_host();  // its hook() refuses
  using Hook = entry::Hook<int (*)(int), &observe>;
  const Result<void> installed = Hook::install(gml::mod::host(), 0x1000);
  REQUIRE_FALSE(installed);
  CHECK(installed.error().message == "hooking 0000000000001000 failed");
  CHECK(Hook::target() == 0);
}

}  // namespace cvap
