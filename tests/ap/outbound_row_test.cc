// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/outbound_row.h"

#include <optional>
#include <string>
#include <utility>

#include "doctest/doctest.h"
#include "gml/archipelago/location_cache.h"

#ifdef CVAP_DEV
#include <array>
#include <cstddef>

#include "cv/fake_display_item.h"
#include "cv/fake_game_thread.h"
#include "ue/game_thread.h"
#endif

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

// Every game and flag uses the same destination wording.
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

#ifdef CVAP_DEV
// Steam mixed page order (research/pickup-ui.md). Read the retained articles only
// after all source rows are gone. The fixture supplies the order, not the game.
TEST_CASE("native send labels survive delayed reads and identical sends") {
  test::display::Trial t;
  test::OnGameThread([&](ue::GameThread thread) {
    test::display::Trial::Resolve(thread);

    for (const auto* player : {"Alice", "Bob", "Claire", "Dave", "Alice", "Bob", "Éva", "雪"}) {
      const auto row = RowFor(Remote("Hookshot", player, "Other", 1));
      t.log.result = t.engine.AddObject("Temporary", t.log.item, t.log.outer);
      REQUIRE(SubmitOutboundPickup(thread, t, t.Target(), row));
    }

    REQUIRE_EQ(t.log.submitted.size(), 8);
    CHECK_EQ(t.names.size(), 8);
    CHECK_FALSE(t.names.contains(t.log.source));
    constexpr std::array<std::size_t, 8> kOrder{0, 1, 2, 3, 7, 6, 5, 4};
    constexpr std::array kExpected{u"Hookshot — Sent to Alice",  u"Hookshot — Sent to Bob",
                                   u"Hookshot — Sent to Claire", u"Hookshot — Sent to Dave",
                                   u"Hookshot — Sent to 雪",     u"Hookshot — Sent to Éva",
                                   u"Hookshot — Sent to Bob",    u"Hookshot — Sent to Alice"};
    for (std::size_t i = 0; i < kOrder.size(); ++i) {
      CHECK_EQ(t.names.at(t.log.submitted.at(kOrder.at(i))), kExpected.at(i));
    }
  });
}

TEST_CASE("native send labels reject malformed or split text before creation") {
  test::display::Trial t;
  test::OnGameThread([&](ue::GameThread thread) {
    test::display::Trial::Resolve(thread);

    for (const std::string& bad :
         {std::string("A\0B", 3), std::string("A\nB"), std::string("A\rB"), std::string("A\xFF"),
          std::string("A\u2028B"), std::string("A\u2029B")}) {
      const auto row = RowFor(Remote("Bow", bad, "Other", 1));
      CHECK_FALSE(SubmitOutboundPickup(thread, t, t.Target(), row));
      const auto item = RowFor(Remote(bad, "Alice", "Other", 1));
      CHECK_FALSE(SubmitOutboundPickup(thread, t, t.Target(), item));
    }
    CHECK_EQ(t.log.spawned, 0);
    CHECK(t.log.submitted.empty());
  });
}

TEST_CASE("native send labels keep the entire name on one declined attempt") {
  test::display::Trial t;
  test::OnGameThread([&](ue::GameThread thread) {
    test::display::Trial::Resolve(thread);
    t.log.accept = false;
    t.log.result = t.engine.AddObject("Temporary", t.log.item, t.log.outer);
    const auto row = RowFor(
        Remote("Progressive Bow of Light and Shadow Upgrade", "Bartholomew_1234", "Other", 1));
    CHECK_FALSE(SubmitOutboundPickup(thread, t, t.Target(), row));
    REQUIRE_EQ(t.log.submitted.size(), 1);
    CHECK_EQ(t.names.at(t.log.submitted.front()),
             u"Progressive Bow of Light and Shadow Upgrade — Sent to Bartholomew_1234");
  });
}
#endif

}  // namespace cvap::ap
