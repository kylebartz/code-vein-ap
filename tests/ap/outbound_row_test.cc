// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/outbound_row.h"

#include <optional>
#include <string>
#include <utility>

#include "doctest/doctest.h"
#include "gml/archipelago/location_cache.h"

namespace cvap::ap {
namespace {

using gml::archipelago::LocationContents;

LocationContents Remote(std::string item, std::string player, std::string game, unsigned flags) {
  return {.location = 1,
          .item = 2,
          .player = 3,
          .flags = flags,
          .own_world = false,
          .item_name = std::move(item),
          .player_name = std::move(player),
          .game = std::move(game)};
}

// The row, failing the test if there is none.
OutboundRow RowFor(const std::optional<LocationContents>& contents) {
  const std::optional<OutboundRow> row = SelectOutboundRow(contents);
  REQUIRE(row.has_value());
  return row.value_or(OutboundRow{});
}

}  // namespace

// The approved send row keeps the recipient in the count column for every game and flag.
TEST_CASE("an outbound row names the item and recipient without quantity or classification") {
  for (unsigned flags = 0; flags < 8; ++flags) {
    CAPTURE(flags);
    const auto foreign = RowFor(Remote("Map Height", "Script", "ChecksFinder", flags));
    CHECK_EQ(foreign.item, "Map Height");
    CHECK_EQ(foreign.destination, "Sent to Script");
    const auto same = RowFor(Remote("Awake MJ018", "Alice", "Code Vein", flags));
    CHECK_EQ(same.item, "Awake MJ018");
    CHECK_EQ(same.destination, "Sent to Alice");
  }
}

TEST_CASE("an outbound row preserves long names") {
  const auto row =
      RowFor(Remote("Progressive Bow of Light and Shadow Upgrade", "Bartholomew_1234", "Other", 1));
  CHECK_EQ(row.item, "Progressive Bow of Light and Shadow Upgrade");
  CHECK_EQ(row.destination, "Sent to Bartholomew_1234");
}

TEST_CASE("an outbound row waits for both names without a placeholder") {
  CHECK_FALSE(SelectOutboundRow(std::nullopt));
  CHECK_FALSE(SelectOutboundRow(Remote("", "Alice", "Code Vein", 2)));
  CHECK_FALSE(SelectOutboundRow(Remote("Hookshot", "", "", 1)));
}

TEST_CASE("an item for this slot gets no outbound row") {
  LocationContents own = Remote("Queen Iron", "Me", "Code Vein", 0);
  own.own_world = true;
  CHECK_FALSE(SelectOutboundRow(own).has_value());
}

}  // namespace cvap::ap
