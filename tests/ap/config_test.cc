// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/config.h"

#include <string_view>

#include "doctest/doctest.h"

namespace cvap::ap {

TEST_CASE("connection config takes literal values and explicit rig opt-in") {
  constexpr std::string_view kInput(
      "# comment\r\nserver = ws://127.0.0.1:38281\r\nslot = Test Player\r\n"
      "password = space # = literal\r\nchecks = delivery-rig\r\n");
  const auto config = ParseConnection(kInput);
  REQUIRE(config.has_value());
  CHECK_EQ(config->server, "ws://127.0.0.1:38281");
  CHECK_EQ(config->slot, "Test Player");
  CHECK_EQ(config->password, "space # = literal");
  CHECK(config->delivery_rig);
}

TEST_CASE("connection config leaves delivery rig checks off without opt-in") {
  const auto config = ParseConnection("server=ws://127.0.0.1:38281\nslot=Test Player\n");
  REQUIRE(config.has_value());
  CHECK_FALSE(config->delivery_rig);
}

TEST_CASE("connection config rejects ambiguity without leaking input") {
  for (const char* text : {"server=host\npassword=secret", "server=host\nslot=name\nslot=secret",
                           "server=host\nslot=name\nsecret", "server=host\nslot=name\nsecret=value",
                           "server=host\nslot=name\nchecks=secret"}) {
    const auto config = ParseConnection(text);
    REQUIRE_FALSE(config.has_value());
    CHECK(config.error().message.find("secret") == std::string_view::npos);
  }
}

}  // namespace cvap::ap
