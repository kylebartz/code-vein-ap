#include "dev/registry.hpp"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include <doctest/doctest.h>
#include <gml/mod.hpp>

#include "base/error.hpp"

namespace cvap {

namespace {

struct Collected {
  std::string text;
  gml::mod::Reply reply() {
    return {[](void* ctx, const char* part) { static_cast<Collected*>(ctx)->text += part; }, this};
  }
};

std::vector<std::string> calls;

Result<void> record(const dev::Call& call) {
  std::string line = "run";
  for (std::size_t i = 0; i < call.arguments().size(); ++i) {
    line += " " + std::string(call.arguments().word(i));
  }
  calls.push_back(line);
  return {};
}
Result<void> failing(const dev::Call& /*call*/) { return fail("it broke"); }
Result<void> ready() { return {}; }
Result<void> not_ready() { return fail("the engine hasn't ticked yet"); }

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
                 .run = &record},
    dev::Command{.name = "hang",
                 .arguments = kSeconds,
                 .help = "blocks the game thread",
                 .needs_game_thread = true,
                 .run = &record},
    dev::Command{.name = "give",
                 .arguments = kGive,
                 .help = "gives",
                 .needs_game_thread = false,
                 .run = &record},
    dev::Command{.name = "broken",
                 .arguments = {},
                 .help = "fails",
                 .needs_game_thread = false,
                 .run = &failing},
};

Result<bool> send(std::string_view line, Collected& out, Result<void> (*game_thread)() = &ready) {
  calls.clear();
  return dev::dispatch(kCommands, line, gml::mod::host(), out.reply(), game_thread);
}

}  // namespace

TEST_CASE("a line splits at spaces, however many") {
  CHECK(dev::split("  hang   2 ") == std::vector<std::string_view>{"hang", "2"});
  CHECK(dev::split("").empty());
  CHECK(dev::split("   ").empty());
}

TEST_CASE("a command runs with its arguments") {
  Collected out;
  CHECK(send("give  Sword 3", out) == Result<bool>(true));
  CHECK(calls == std::vector<std::string>{"run Sword 3"});
  CHECK(send("hang 120", out) == Result<bool>(true));
  CHECK(calls == std::vector<std::string>{"run 120"});
}

TEST_CASE("a line no command has is left to the host") {
  Collected out;
  CHECK(send("status", out) == Result<bool>(false));
  CHECK(send("", out) == Result<bool>(false));
  CHECK(calls.empty());
}

TEST_CASE("wrong arguments get the usage, and the command doesn't run") {
  Collected out;
  const auto error = [&](std::string_view line) {
    const Result<bool> result = send(line, out);
    REQUIRE_FALSE(result);
    CHECK(calls.empty());
    return result.error().message;
  };

  CHECK(error("hang") == "usage: hang <seconds>");
  CHECK(error("hang 2 3") == "usage: hang <seconds>");
  CHECK(error("engine now") == "usage: engine");

  CHECK(error("hang 0") == "hang <seconds>: <seconds> is an integer from 1 to 120");
  CHECK(error("hang 121") == "hang <seconds>: <seconds> is an integer from 1 to 120");
  CHECK(error("hang 2s") == "hang <seconds>: <seconds> is an integer from 1 to 120");
  CHECK(error("give Sword many") == "give <item> <count>: <count> is an integer from 1 to 99");
}

TEST_CASE("a command that needs the game thread waits for it to be ready") {
  Collected out;
  const Result<bool> refused = send("hang 2", out, &not_ready);
  REQUIRE_FALSE(refused);
  CHECK(refused.error().message == "the engine hasn't ticked yet");
  CHECK(calls.empty());

  CHECK(send("engine", out, &not_ready) == Result<bool>(true));  // it doesn't need it
}

TEST_CASE("a command's error is the dispatch's") {
  Collected out;
  const Result<bool> result = send("broken", out);
  REQUIRE_FALSE(result);
  CHECK(result.error().message == "it broke");
}

TEST_CASE("help lists every command, aligned") {
  Collected out;
  CHECK(send("help", out) == Result<bool>(true));
  CHECK(out.text ==
        "code-vein-ap development commands:\n"
        "  engine               checks the engine\n"
        "  hang <seconds>       blocks the game thread\n"
        "  give <item> <count>  gives\n"
        "  broken               fails\n");
}

}  // namespace cvap
