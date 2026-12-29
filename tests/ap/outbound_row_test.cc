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

// The text is docs/scope.md's example; the game stays out of it and in the row's data.
TEST_CASE("an outbound row names the item and recipient, and keeps the game apart") {
  const OutboundRow foreign = RowFor(Remote("Hookshot", "Alice", "A Link to the Past", 1));
  CHECK_EQ(foreign.text, "Hookshot for Alice");
  CHECK_EQ(foreign.recipient_game, RecipientGame::kOther);
  CHECK_EQ(foreign.game, "A Link to the Past");

  const OutboundRow same = RowFor(Remote("Queen Iron", "Bob", "Code Vein", 0));
  CHECK_EQ(same.text, "Queen Iron for Bob");
  CHECK_EQ(same.recipient_game, RecipientGame::kCodeVein);
  CHECK_FALSE(foreign.details_pending);
  CHECK_FALSE(same.details_pending);
}

// Precedence from Archipelago's text client (NetUtils.py, JSONtoTextParser._handle_item_name):
// progression, then useful, then trap, else filler.
TEST_CASE("an outbound row's icon follows Archipelago's precedence for combined flags") {
  struct Case {
    unsigned flags;
    OutboundIcon icon;
  };
  for (const Case c : {Case{.flags = 0, .icon = OutboundIcon::kFiller},
                       Case{.flags = 1, .icon = OutboundIcon::kProgression},
                       Case{.flags = 2, .icon = OutboundIcon::kUseful},
                       Case{.flags = 4, .icon = OutboundIcon::kTrap},
                       Case{.flags = 3, .icon = OutboundIcon::kProgression},
                       Case{.flags = 5, .icon = OutboundIcon::kProgression},
                       Case{.flags = 6, .icon = OutboundIcon::kUseful},
                       Case{.flags = 7, .icon = OutboundIcon::kProgression}}) {
    CAPTURE(c.flags);
    const OutboundRow row = RowFor(Remote("Item", "Alice", "Other", c.flags));
    CHECK_EQ(row.icon, c.icon);
  }
}

TEST_CASE("an outbound row says what is pending and invents no name") {
  const OutboundRow no_item = RowFor(Remote("", "Alice", "A Link to the Past", 2));
  CHECK_EQ(no_item.text, "Item details pending for Alice");
  CHECK_EQ(no_item.icon, OutboundIcon::kUseful);
  CHECK(no_item.details_pending);

  const OutboundRow no_player = RowFor(Remote("Hookshot", "", "", 1));
  CHECK_EQ(no_player.text, "Hookshot for another player");
  CHECK_EQ(no_player.recipient_game, RecipientGame::kUnknown);
  CHECK(no_player.details_pending);

  const OutboundRow no_contents = RowFor(std::nullopt);
  CHECK_EQ(no_contents.text, "Item details pending");
  CHECK_EQ(no_contents.icon, OutboundIcon::kPending);
  CHECK_EQ(no_contents.recipient_game, RecipientGame::kUnknown);
  CHECK(no_contents.game.empty());
  CHECK(no_contents.details_pending);
}

// archipelago/SPEC.md, "What the player sees": show a check's result when it isn't kSending, for
// example "sends when connected".
TEST_CASE("a collection notice says when the check waits for a connection") {
  const OutboundRow row = RowFor(Remote("Hookshot", "Alice", "A Link to the Past", 1));
  CHECK_EQ(CollectionNotice(row, false), "Hookshot for Alice");
  CHECK_EQ(CollectionNotice(row, true), "Hookshot for Alice (sends when connected)");
}

TEST_CASE("an item for this slot gets no outbound row") {
  LocationContents own = Remote("Queen Iron", "Me", "Code Vein", 0);
  own.own_world = true;
  CHECK_FALSE(SelectOutboundRow(own).has_value());
}

}  // namespace cvap::ap
