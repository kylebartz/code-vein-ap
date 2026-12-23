// The development command registry: each command declares its name, its arguments, its help
// line and whether it needs the game thread; the registry parses and checks the arguments, refuses
// a command that needs the game thread before the engine ticks, and lists them all for `help`.
// Commands are sent through the hot-reload host's port (`task host -- <command>`) and run on its
// command thread.
#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gml/mod.hpp>

#include "base/error.hpp"

namespace cvap::dev {

// An argument a command takes: a word, or an integer in [min, max].
struct Argument {
  enum class Kind : unsigned char { kWord, kInteger };
  std::string_view name;  // as help shows it: hang <seconds>
  Kind kind = Kind::kWord;
  int min = 0;
  int max = 0;
};

// A command line, split at spaces, with its arguments checked against the command's.
class Arguments {
 public:
  Arguments() = default;
  explicit Arguments(std::vector<std::string_view> words) : words_(std::move(words)) {}

  [[nodiscard]] std::size_t size() const { return words_.size(); }
  [[nodiscard]] std::string_view word(std::size_t index) const { return words_.at(index); }
  // An integer argument, already checked against its range.
  [[nodiscard]] int integer(std::size_t index) const;

 private:
  std::vector<std::string_view> words_;
};

// What a command gets: the host, its arguments, and the reply to write to.
class Call {
 public:
  Call(const gml::mod::Host& host, const Arguments& arguments, const gml::mod::Reply& reply)
      : host_(&host), arguments_(&arguments), reply_(&reply) {}

  [[nodiscard]] const gml::mod::Host& host() const { return *host_; }
  [[nodiscard]] const Arguments& arguments() const { return *arguments_; }
  [[nodiscard]] const gml::mod::Reply& reply() const { return *reply_; }

 private:
  const gml::mod::Host* host_;
  const Arguments* arguments_;
  const gml::mod::Reply* reply_;
};

struct Command {
  std::string_view name;
  std::span<const Argument> arguments;
  std::string_view help;  // one line: what it does
  bool needs_game_thread =
      false;  // refused with the engine-hasn't-ticked error before the first tick
  Result<void> (*run)(const Call& call) = nullptr;
};

// The first line of `help` (`task package` checks a release DLL doesn't hold it).
inline constexpr std::string_view kHelpTitle = "code-vein-ap development commands:";

// The command `line` names, run with its arguments: false if no command (or `help`) has its name.
// A command that needs the game thread runs only if game_thread_ready() succeeds
// (ue::game_thread_ready; a test's own).
[[nodiscard]] Result<bool> dispatch(std::span<const Command> commands, std::string_view line,
                                    const gml::mod::Host& host, const gml::mod::Reply& reply,
                                    Result<void> (*game_thread_ready)());

// `help`: every command with its arguments and help line, aligned.
[[nodiscard]] std::string help(std::span<const Command> commands);

// The line split at spaces, empty words left out.
[[nodiscard]] std::vector<std::string_view> split(std::string_view line);

// The arguments of `command` in `words` (its name first), or what is wrong with them.
[[nodiscard]] Result<Arguments> parse(const Command& command, std::vector<std::string_view> words);

}  // namespace cvap::dev
