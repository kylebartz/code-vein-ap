// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/config.h"

#include <cstddef>
#include <format>
#include <ranges>
#include <set>
#include <string>
#include <string_view>

#include "base/error.h"

namespace cvap::ap {

namespace {

std::string_view Trim(std::string_view text) {
  constexpr std::string_view kSpaces = " \t\r";
  const auto first = text.find_first_not_of(kSpaces);
  if (first == std::string_view::npos) return {};
  return text.substr(first, text.find_last_not_of(kSpaces) - first + 1);
}

}  // namespace

Result<Connection> ParseConnection(std::string_view input) {
  Connection connection;
  std::set<std::string> keys;
  std::size_t number = 0;
  for (const auto line : input | std::views::split('\n')) {
    ++number;
    const auto text = Trim(std::string_view(line.begin(), line.end()));
    if (text.empty() || text.starts_with('#')) continue;

    const auto equal = text.find('=');
    if (equal == std::string_view::npos) {
      return Fail(std::format("missing '=' on config line {}", number));
    }
    const auto key = Trim(text.substr(0, equal));
    const auto value = Trim(text.substr(equal + 1));
    if (!keys.emplace(key).second) {
      return Fail(std::format("duplicate setting on config line {}", number));
    }

    if (key == "server") {
      connection.server = value;
    } else if (key == "slot") {
      connection.slot = value;
    } else if (key == "password") {
      connection.password = value;
    } else if (key == "checks" && value == "delivery-rig") {
      connection.delivery_rig = true;
    } else {
      return Fail(std::format("unsupported setting on config line {}", number));
    }
    if (value.find_first_of("\r\n\0", 0, 3) != std::string_view::npos) {
      return Fail(std::format("invalid control character on config line {}", number));
    }
  }
  if (connection.server.empty() || connection.slot.empty()) {
    return Fail("Archipelago config requires server and slot");
  }
  return connection;
}

}  // namespace cvap::ap
