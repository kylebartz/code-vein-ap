// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/chat_hud.h"

#include <chrono>
#include <string>
#include <utility>
#include <vector>

#include "doctest/doctest.h"
#include "gml/archipelago/client.h"
#include "gml/archipelago/items.h"
#include "gml/archipelago/location_cache.h"
#include "gml/archipelago/session.h"

#include "ap/chat_feed.h"
#include "ap/outbound_row.h"

namespace cvap::ap {
namespace {
using std::chrono_literals::operator""s;
namespace ev = gml::archipelago::event;
constexpr ChatFeed::Clock::time_point kStart{};

ev::Connected Connected() {
  ev::Connected event;
  event.team = 1;
  event.slot = 2;
  event.slot_data = "private";
  return event;
}

ev::PrintJSON Speech(std::string message) {
  ev::PrintJSON event;
  event.type = "Chat";
  event.team = 1;
  event.slot = 7;
  event.message = std::move(message);
  return event;
}

struct Field {
  ChatFeed feed;
  ChatHud hud;

  const std::vector<ChatLine>& Show(std::chrono::milliseconds elapsed = 0s,
                                    ChatSurface surface = ChatSurface::kClear) {
    return hud.Update(feed, surface, kStart + elapsed);
  }

  void Receive(const gml::archipelago::Event& event) {
    feed.Observe(event, kStart);
    Show();
  }
};
}  // namespace

TEST_CASE("room bursts retain one local row and only the last two admitted messages") {
  Field field;
  field.Receive(Connected());
  for (int i = 0; i < 1000; ++i) field.Receive(Speech(std::to_string(i)));

  const auto& lines = field.Show();
  REQUIRE_EQ(lines.size(), 3U);
  CHECK(lines[0].text == u"Connected");
  CHECK(lines[1].text == u"Player 7: 2");
  CHECK(lines[2].text == u"Player 7: 3");
  CHECK_EQ(field.feed.Entries().size(), 5U);
}

TEST_CASE(
    "menu and dialog obstructions pause display time including messages arriving under them") {
  Field field;
  field.Receive(Connected());
  CHECK(field.Show(5s, ChatSurface::kObstructed).empty());
  field.feed.MissingSeal();
  CHECK(field.Show(30s, ChatSurface::kObstructed).empty());

  REQUIRE_EQ(field.Show(60s).size(), 2U);
  CHECK_EQ(field.Show(62s)[0].opacity, 0.5F);
  REQUIRE_EQ(field.Show(63s).size(), 1U);
  CHECK(field.Show(63s).front().text == u"Missing Oliver's Seal");
  CHECK(field.Show(68s).empty());
  CHECK_EQ(field.feed.Entries().size(), 2U);
}

TEST_CASE("hidden HUD and travel retire rows without replay, detach discards history") {
  Field field;
  field.Receive(Connected());
  REQUIRE_EQ(field.Show().size(), 1U);
  for (auto surface : {ChatSurface::kHidden, ChatSurface::kAbsent}) {
    CHECK(field.Show(0s, surface).empty());
    field.feed.GoalConfirmed();
    CHECK(field.Show(0s, surface).empty());
    CHECK(field.Show().empty());
    field.Receive(Speech("again"));
    CHECK_EQ(field.Show().size(), 1U);
  }
  CHECK_EQ(field.feed.Entries().size(), 5U);
  field = Field{};
  CHECK(field.Show().empty());
  CHECK(field.feed.Entries().empty());
  field.Receive(Connected());
  REQUIRE_EQ(field.Show().size(), 1U);
  CHECK(field.Show().front().text == u"Connected");
}

TEST_CASE("only consumed rows show sends even across reconnect and replay") {
  Field field;
  field.Receive(Connected());
  gml::archipelago::LocationContents contents;
  contents.item_name = "Axe";
  CHECK_FALSE(SelectOutboundRow(contents));
  contents.player_name = "Alice";
  const ev::CheckConfirmed confirmed{.location = 83, .contents = contents};
  field.Receive(confirmed);
  auto print = Speech("Sent Axe to Alice");
  print.type = "ItemSend";
  field.Receive(print);
  REQUIRE_EQ(field.Show().size(), 1U);

  const auto row = SelectOutboundRow(contents);
  REQUIRE(row);
  field.feed.Sent(*row);
  REQUIRE_EQ(field.Show().size(), 2U);
  CHECK(field.Show().back().text == u"Sent to Alice · Axe");
  field.Receive(ev::Disconnected{});
  field.Receive(Connected());
  field.Receive(confirmed);
  field.Receive(ev::PickupsConfirmed{});
  REQUIRE_EQ(field.Show().size(), 3U);
  CHECK(field.Show()[0].text == u"Sent to Alice · Axe");
  CHECK(field.Show()[1].text == u"Disconnected");
  CHECK(field.Show()[2].text == u"Connected");
}

TEST_CASE(
    "identical consumed sends at full history are fresh and silent changes never reset fade") {
  Field field;
  for (int i = 0; i < 32; ++i) {
    field.feed.Sent({.item = "Axe", .destination = "Sent to Alice"});
    field.Show();
  }
  REQUIRE_EQ(field.Show(7s).size(), 3U);
  field.feed.Sent({.item = "Axe", .destination = "Sent to Alice"});
  REQUIRE_EQ(field.Show(7s).size(), 3U);
  field.feed.Summarize({0});
  field.feed.Observe(ev::CheckConfirmed{}, kStart + 8s);
  REQUIRE_EQ(field.Show(8s).size(), 1U);
  CHECK_EQ(field.Show(8s).back().opacity, 1.F);
  CHECK(field.Show(15s).empty());
}

TEST_CASE(
    "hidden commands and credential assignments stay out while ordinary speech stays speech") {
  Field field;
  field.Receive(Connected());
  for (const auto* text : {"\u034f!admin private", "\ufe0f/login private", "token : private",
                           "password=private", "ws://user:private@host"}) {
    field.Receive(Speech(text));
  }
  CHECK_EQ(field.feed.Entries().size(), 1U);
  field.Receive(Speech("Sent Axe to Alice! 1/2"));
  field.Receive(ev::Refused{{"private"}});
  REQUIRE_EQ(field.Show().size(), 3U);
  CHECK(field.Show()[1].text == u"Player 7: Sent Axe to Alice! 1/2");
  CHECK(field.Show()[1].room);
  CHECK(field.Show()[2].text == u"Connection refused");
}

TEST_CASE("long Unicode clips before a surrogate pair and retains both outbound labels") {
  Field field;
  field.Receive(Connected());
  field.Receive(Speech(std::string(60, 'a') + "😀" + std::string(300, 'b')));
  REQUIRE_EQ(field.Show().size(), 2U);
  CHECK(field.Show().back().text == u"Player 7: " + std::u16string(60, u'a') + u"…");
  field.feed.Sent({.item = std::string(200, 'x'), .destination = "Sent to 凛"});
  REQUIRE_EQ(field.Show().size(), 3U);
  CHECK(field.Show().back().text == u"Sent to 凛 · " + std::u16string(33, u'x') + u"…");
}

TEST_CASE("hint, held reason, applied retry and catch-up remain distinct") {
  Field field;
  field.Receive(Connected());
  auto hint = Speech("private");
  hint.type = "Hint";
  hint.receiving = 2;
  hint.found = false;
  hint.item = gml::archipelago::Item{.index = 1, .item = 71, .location = 83, .player = 7};
  field.Receive(hint);
  field.Receive(hint);
  REQUIRE_EQ(field.Show().size(), 2U);
  CHECK(field.Show().back().text == u"Hint: item 71 for 2 at 83 in world 7");
  field.feed.Recorded({.item = *hint.item, .status = DeliveryStatus::kNotGiven});
  field.Show();
  field.feed.Recorded({.item = *hint.item, .status = DeliveryStatus::kApplied});
  field.Show();
  field.feed.Recorded({.item = *hint.item, .status = DeliveryStatus::kNotGiven});
  field.Show();
  field.feed.Summarize({4});
  REQUIRE_EQ(field.Show().size(), 3U);
  CHECK(field.Show()[0].text == u"Held 71: the game did not give the item");
  CHECK(field.Show()[1].text == u"Received item 71");
  CHECK(field.Show()[2].text == u"Caught up: 4 applied");
}

TEST_CASE("multiple identical appends at capacity replace exactly two aging rows") {
  Field field;
  for (int i = 0; i < 32; ++i) field.feed.Sent({.item = "Axe", .destination = "Sent to Alice"});
  REQUIRE_EQ(field.Show().size(), 3U);

  field.feed.Sent({.item = "Axe", .destination = "Sent to Alice"});
  field.feed.Observe(Speech("!admin"), kStart + 7s);
  field.feed.Sent({.item = "Axe", .destination = "Sent to Alice"});
  REQUIRE_EQ(field.Show(7s).size(), 3U);
  CHECK_EQ(field.Show(7s)[0].opacity, 0.5F);
  CHECK_EQ(field.Show(8s).size(), 2U);
  CHECK(field.Show(15s).empty());
}

TEST_CASE("selective eviction inside full history cannot replay old local or room entries") {
  Field field;
  field.feed.Observe(Connected(), kStart);
  field.feed.Observe(Speech("oldest room"), kStart);
  for (int i = 0; i < 29; ++i) field.feed.MissingSeal();
  field.feed.Observe(Speech("old room"), kStart);
  REQUIRE_EQ(field.Show().size(), 3U);

  field.feed.Observe(Speech("new room"), kStart + 8s);
  field.feed.Observe(Speech("/admin"), kStart + 8s);
  field.feed.Observe(Speech("last room"), kStart + 8s);
  REQUIRE_EQ(field.Show(8s).size(), 2U);
  CHECK(field.Show(8s)[0].text == u"Player 7: new room");
  CHECK(field.Show(8s)[1].text == u"Player 7: last room");
  CHECK(field.Show(16s).empty());
}

TEST_CASE("reset and identical refill supersede stale attachment snapshots") {
  Field field;
  field.Receive(Connected());
  field.Receive(Speech("hello"));
  auto stale = field.feed;
  stale.GoalConfirmed();

  field.feed.Reset();
  field.feed.Observe(Connected(), kStart + 7s);
  field.feed.Observe(Speech("hello"), kStart + 7s);
  REQUIRE_EQ(field.Show(7s).size(), 2U);
  CHECK_EQ(field.Show(7s)[0].opacity, 1.F);
  CHECK(field.hud.Update(stale, ChatSurface::kClear, kStart + 8s).empty());
  REQUIRE_EQ(field.Show(8s).size(), 2U);
  CHECK(field.Show(8s).back().text == u"Player 7: hello");
  field.feed.Reset();
  CHECK(field.Show(8s).empty());
}

TEST_CASE("hidden intervals consume unseen appends before the next clear frame") {
  Field field;
  field.Receive(Connected());
  REQUIRE_EQ(field.Show().size(), 1U);
  CHECK(field.Show(1s, ChatSurface::kHidden).empty());
  for (int i = 0; i < 1000; ++i) field.feed.MissingSeal();
  CHECK(field.Show(2s).empty());
  field.feed.GoalConfirmed();
  REQUIRE_EQ(field.Show(2s).size(), 1U);
  CHECK(field.Show(2s).front().text == u"Goal complete");
}

TEST_CASE("a new room line evicted before reading cannot revive the preceding local line") {
  Field field;
  field.feed.Observe(Connected(), kStart);
  for (int i = 0; i < 31; ++i) field.feed.MissingSeal();
  REQUIRE_EQ(field.Show().size(), 3U);

  field.feed.Observe(Speech("lost"), kStart + 9s);
  field.feed.Observe(Speech("retained"), kStart + 9s);
  REQUIRE_EQ(field.Show(9s).size(), 1U);
  CHECK(field.Show(9s).front().text == u"Player 7: retained");
}

TEST_CASE("first clear frame resumes a fading line and shows fresh menu traffic at full opacity") {
  Field field;
  field.Receive(Connected());
  CHECK(field.Show(7s, ChatSurface::kObstructed).empty());
  field.feed.GoalConfirmed();
  REQUIRE_EQ(field.Show(600s).size(), 2U);
  CHECK_EQ(field.Show(600s)[0].opacity, 0.5F);
  CHECK_EQ(field.Show(600s)[1].opacity, 1.F);
  REQUIRE_EQ(field.Show(601s).size(), 1U);
  CHECK(field.Show(601s).front().text == u"Goal complete");
}

}  // namespace cvap::ap
