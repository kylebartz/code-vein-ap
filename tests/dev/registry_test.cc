// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "dev/registry.h"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "doctest/doctest.h"
#include "gml/mod.h"

#include "base/error.h"

namespace cvap {

namespace {

struct Collected {
  std::string text;
  gml::mod::Reply Reply() {
    return {[](void* ctx, const char* part) { static_cast<Collected*>(ctx)->text += part; }, this};
  }
};

std::vector<std::string> calls;

Result<void> Record(const dev::Call& call) {
  std::string line = "run";
  for (std::size_t i = 0; i < call.Arguments().Size(); ++i) {
    line += " " + std::string(call.Arguments().Word(i));
  }
  calls.push_back(line);
  return {};
}
Result<void> Failing(const dev::Call& /*call*/) { return Fail("it broke"); }
Result<void> Ready() { return {}; }
Result<void> NotReady() { return Fail("the engine hasn't ticked yet"); }

constexpr std::array kSeconds = {
    dev::Argument{.name = "seconds", .kind = dev::Argument::Kind::kInteger, .min = 1, .max = 120}};
constexpr std::array kGive = {
    dev::Argument{.name = "item", .kind = dev::Argument::Kind::kWord, .min = 0, .max = 0},
    dev::Argument{.name = "count", .kind = dev::Argument::Kind::kInteger, .min = 1, .max = 99}};
constexpr std::array kCommands = {
    dev::Command{.name = "engine",
                 .arguments = {},
                 .help = "checks the engine",
                 .needs_game_thread = false,
                 .run = &Record},
    dev::Command{.name = "hang",
                 .arguments = kSeconds,
                 .help = "blocks the game thread",
                 .needs_game_thread = true,
                 .run = &Record},
    dev::Command{.name = "give",
                 .arguments = kGive,
                 .help = "gives",
                 .needs_game_thread = false,
                 .run = &Record},
    dev::Command{.name = "broken",
                 .arguments = {},
                 .help = "fails",
                 .needs_game_thread = false,
                 .run = &Failing},
};

Result<bool> Send(std::string_view line, Collected& out, Result<void> (*game_thread)() = &Ready) {
  calls.clear();
  return dev::Dispatch(kCommands, line, gml::mod::CurrentHost(), out.Reply(), game_thread);
}

}  // namespace

TEST_CASE("a line splits at spaces, however many") {
  CHECK_EQ(dev::Split("  hang   2 "), std::vector<std::string_view>{"hang", "2"});
  CHECK(dev::Split("").empty());
  CHECK(dev::Split("   ").empty());
}

TEST_CASE("a command runs with its arguments") {
  Collected out;
  CHECK_EQ(Send("give  Sword 3", out), Result<bool>(true));
  CHECK_EQ(calls, std::vector<std::string>{"run Sword 3"});
  CHECK_EQ(Send("hang 120", out), Result<bool>(true));
  CHECK_EQ(calls, std::vector<std::string>{"run 120"});
}

TEST_CASE("a line no command has is left to the host") {
  Collected out;
  CHECK_EQ(Send("status", out), Result<bool>(false));
  CHECK_EQ(Send("", out), Result<bool>(false));
  CHECK(calls.empty());
}

TEST_CASE("wrong arguments get the usage, and the command doesn't run") {
  Collected out;
  const auto error = [&](std::string_view line) {
    const Result<bool> result = Send(line, out);
    REQUIRE_FALSE(result);
    CHECK(calls.empty());
    return result.error().message;
  };

  CHECK_EQ(error("hang"), "usage: hang <seconds>");
  CHECK_EQ(error("hang 2 3"), "usage: hang <seconds>");
  CHECK_EQ(error("engine now"), "usage: engine");

  CHECK_EQ(error("hang 0"), "hang <seconds>: <seconds> is an integer from 1 to 120");
  CHECK_EQ(error("hang 121"), "hang <seconds>: <seconds> is an integer from 1 to 120");
  CHECK_EQ(error("hang 2s"), "hang <seconds>: <seconds> is an integer from 1 to 120");
  CHECK_EQ(error("give Sword many"), "give <item> <count>: <count> is an integer from 1 to 99");
}

TEST_CASE("a command that needs the game thread waits for it to be ready") {
  Collected out;
  const Result<bool> refused = Send("hang 2", out, &NotReady);
  REQUIRE_FALSE(refused);
  CHECK_EQ(refused.error().message, "the engine hasn't ticked yet");
  CHECK(calls.empty());

  CHECK_EQ(Send("engine", out, &NotReady), Result<bool>(true));  // it doesn't need it
}

TEST_CASE("a command's error is the dispatch's") {
  Collected out;
  const Result<bool> result = Send("broken", out);
  REQUIRE_FALSE(result);
  CHECK_EQ(result.error().message, "it broke");
}

TEST_CASE("help lists every command, aligned") {
  Collected out;
  CHECK_EQ(Send("help", out), Result<bool>(true));
  CHECK_EQ(out.text,
           "code-vein-ap development commands:\n"
           "  engine               checks the engine\n"
           "  hang <seconds>       blocks the game thread\n"
           "  give <item> <count>  gives\n"
           "  broken               fails\n");
}

}  // namespace cvap
