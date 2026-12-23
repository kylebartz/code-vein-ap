// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "dev/registry.h"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <expected>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "gml/mod.hpp"

#include "base/error.h"

namespace cvap::dev {

namespace {

// The whole word as a decimal integer, or nothing.
std::optional<int> ToInteger(std::string_view word) {
  int value = 0;
  const char* last = std::to_address(word.end());
  const auto [end, error] = std::from_chars(std::to_address(word.begin()), last, value);
  if (error != std::errc() || end != last) return std::nullopt;
  return value;
}

// "hang <seconds>"
std::string Usage(const Command& command) {
  std::string out(command.name);
  for (const Argument& argument : command.arguments) out += std::format(" <{}>", argument.name);
  return out;
}

}  // namespace

int Arguments::Integer(std::size_t index) const { return ToInteger(Word(index)).value_or(0); }

std::vector<std::string_view> Split(std::string_view line) {
  std::vector<std::string_view> words;
  while (!line.empty()) {
    const std::size_t start = line.find_first_not_of(' ');
    if (start == std::string_view::npos) break;
    line.remove_prefix(start);
    const std::size_t end = std::min(line.find(' '), line.size());
    words.push_back(line.substr(0, end));
    line.remove_prefix(end);
  }
  return words;
}

Result<Arguments> Parse(const Command& command, std::vector<std::string_view> words) {
  if (words.size() != command.arguments.size() + 1) {
    return Fail(std::format("usage: {}", Usage(command)));
  }

  for (std::size_t i = 0; i < command.arguments.size(); ++i) {
    const Argument& argument = command.arguments[i];
    if (argument.kind != Argument::Kind::kInteger) continue;
    const std::optional<int> value = ToInteger(words[i + 1]);
    if (!value || *value < argument.min || *value > argument.max) {
      return Fail(std::format("{}: <{}> is an integer from {} to {}", Usage(command), argument.name,
                              argument.min, argument.max));
    }
  }

  words.erase(words.begin());
  return Arguments(std::move(words));
}

std::string Help(std::span<const Command> commands) {
  std::size_t width = 0;
  for (const Command& command : commands) width = std::max(width, Usage(command).size());

  std::string out(kHelpTitle);
  out += '\n';
  for (const Command& command : commands) {
    out += std::format("  {:<{}}  {}\n", Usage(command), width, command.help);
  }
  return out;
}

Result<bool> Dispatch(std::span<const Command> commands, std::string_view line,
                      const gml::mod::Host& host, const gml::mod::Reply& reply,
                      Result<void> (*game_thread_ready)()) {
  std::vector<std::string_view> words = Split(line);
  if (words.empty()) return false;
  if (words.size() == 1 && words[0] == "help") {
    reply.text(Help(commands).c_str());
    return true;
  }

  const auto command = std::ranges::find(commands, words[0], &Command::name);
  if (command == commands.end()) return false;

  const Result<Arguments> arguments = Parse(*command, std::move(words));
  if (!arguments) return std::unexpected(arguments.error());

  if (command->needs_game_thread) {
    if (const Result<void> ready = game_thread_ready(); !ready) {
      return std::unexpected(ready.error());
    }
  }

  const Result<void> done = command->run(Call(host, *arguments, reply));
  if (!done) return std::unexpected(done.error());
  return true;
}

}  // namespace cvap::dev
