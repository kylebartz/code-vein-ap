// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/chat_feed.h"

#include <chrono>
#include <cstddef>
#include <string>
#include <utility>
#include <variant>

#include "doctest/doctest.h"
#include "gml/archipelago/client.h"
#include "gml/archipelago/items.h"
#include "gml/archipelago/location_cache.h"
#include "gml/archipelago/session.h"

#include "ap/outbound_row.h"

namespace cvap::ap {
namespace {

namespace ev = gml::archipelago::event;
constexpr ChatFeed::Clock::time_point kStart{};

ev::Connected Connection() {
  ev::Connected connected;
  connected.team = 0;
  connected.slot = 2;
  connected.slot_data = "private";
  connected.checked_locations = {611000};
  return connected;
}

ChatFeed ConnectedFeed() {
  ChatFeed feed;
  feed.Observe(Connection(), kStart);
  return feed;
}

// AP 0.6.8 MultiServer.ClientMessageProcessor includes commands too.
ev::PrintJSON Chat(std::string message) {
  ev::PrintJSON packet;
  packet.type = "Chat";
  packet.team = 0;
  packet.slot = 3;
  packet.message = std::move(message);
  packet.parts.resize(1);
  packet.parts.front().text = "private";
  return packet;
}

// NetUtils.Hint carries finder, receiver and found without a team.
ev::PrintJSON Hint(int finder, int receiver) {
  ev::PrintJSON packet;
  packet.type = "Hint";
  packet.receiving = receiver;
  packet.item = gml::archipelago::Item{.index = -1, .item = 71, .location = 83, .player = finder};
  packet.found = false;
  return packet;
}

template <typename T>
const T& Entry(const ChatFeed& feed, std::size_t index) {
  REQUIRE_LT(index, feed.Entries().size());
  REQUIRE(std::holds_alternative<T>(feed.Entries()[index]));
  return std::get<T>(feed.Entries()[index]);
}

}  // namespace

TEST_CASE("chat names reject credentials, commands, placeholder IDs and unsafe text") {
  for (const auto* label :
       {"password=private", "\u034f!admin private", "ws://example", "3", "Item 610001",
        "Location 611000", "Player 7", "bad\nlabel", "text\u202eabc\u202c", "\xff", "   "}) {
    CHECK(ChatLabel(label).empty());
  }
  CHECK(ChatLabel(std::string(257, 'a')).empty());
  CHECK_EQ(ChatLabel("Queen Iron"), "Queen Iron");
  CHECK_EQ(ChatLabel("凛 2"), "凛 2");
  CHECK_EQ(ChatLabel("Awake MJ018"), "Awake MJ018");
}

TEST_CASE("chat uses the player's message and leaves check-like prose as speech") {
  auto feed = ConnectedFeed();

  feed.Observe(Chat("Sent Axe to Alice"), kStart);
  CHECK_EQ(Entry<PlayerChat>(feed, 1).slot, 3);
  CHECK_EQ(Entry<PlayerChat>(feed, 1).message, "Sent Axe to Alice");
  CHECK_EQ(feed.Entries().size(), 2U);
}

TEST_CASE("chat excludes commands, controls, missing senders and unrelated traffic") {
  auto feed = ConnectedFeed();

  for (const auto* text : {"!admin login private", "   !hint Axe", " /login private",
                           "\t!admin private", "\r\n!admin private", "　!admin private",
                           "look\n!admin private", "a\x7f", "\xC2\x85!", "  ", "", "\xff"}) {
    feed.Observe(Chat(text), kStart);
  }
  feed.Observe(Chat(std::string("A\0B", 3)), kStart);

  auto packet = Chat("private");
  packet.slot.reset();
  feed.Observe(packet, kStart);
  packet.slot = 0;
  feed.Observe(packet, kStart);
  packet.slot = 3;
  packet.team.reset();
  feed.Observe(packet, kStart);
  packet.team = 1;
  feed.Observe(packet, kStart);

  for (const auto* type : {"ServerChat", "CommandResult", "Join", "ItemCheat", "", "Other"}) {
    packet = Chat("private");
    packet.type = type;
    feed.Observe(packet, kStart);
  }
  feed.Observe(ev::Log{.level = ev::Log::Level::kError, .text = "private"}, kStart);
  CHECK_EQ(feed.Entries().size(), 1U);

  feed.Observe(Chat("Good luck!"), kStart);
  CHECK_EQ(Entry<PlayerChat>(feed, 1).message, "Good luck!");
}

TEST_CASE("chat hints use the local finder or recipient and suppress repeated states") {
  auto feed = ConnectedFeed();

  feed.Observe(Hint(3, 4), kStart);
  auto packet = Hint(2, 3);
  packet.item.reset();
  feed.Observe(packet, kStart);

  packet = Hint(2, 3);
  packet.receiving.reset();
  feed.Observe(packet, kStart);

  packet = Hint(2, 3);
  packet.found.reset();
  feed.Observe(packet, kStart);

  packet = Hint(2, 3);
  packet.team = 1;
  feed.Observe(packet, kStart);
  CHECK_EQ(feed.Entries().size(), 1U);

  feed.Observe(Hint(2, 3), kStart);
  feed.Observe(Hint(3, 2), kStart);
  feed.Observe(Hint(2, 3), kStart);
  CHECK_EQ(Entry<ChatHint>(feed, 1).receiver, 3);
  CHECK_EQ(Entry<ChatHint>(feed, 2).finder, 3);
  CHECK_EQ(Entry<ChatHint>(feed, 2).item, 71);
  CHECK_EQ(Entry<ChatHint>(feed, 2).location, 83);
  CHECK_FALSE(Entry<ChatHint>(feed, 2).found);

  packet = Hint(3, 2);
  packet.found = true;
  feed.Observe(packet, kStart);
  CHECK(Entry<ChatHint>(feed, 3).found);
  CHECK_EQ(feed.Entries().size(), 4U);
}

TEST_CASE("chat reports connection transitions once and resets the whole attachment") {
  auto feed = ConnectedFeed();

  feed.Observe(Connection(), kStart);
  feed.Observe(ev::Disconnected{}, kStart);
  feed.Observe(ev::Disconnected{}, kStart);
  feed.Observe(Chat("stale"), kStart);
  feed.Observe(ev::Refused{{"private"}}, kStart);
  feed.Observe(Connection(), kStart);

  CHECK_EQ(Entry<ChatStatus>(feed, 0), ChatStatus::kConnected);
  CHECK_EQ(Entry<ChatStatus>(feed, 1), ChatStatus::kDisconnected);
  CHECK_EQ(Entry<ChatStatus>(feed, 2), ChatStatus::kRefused);
  CHECK_EQ(Entry<ChatStatus>(feed, 3), ChatStatus::kConnected);

  for (int i = 0; i < 4; ++i) feed.Observe(Chat(std::to_string(i)), kStart);
  feed.Reset();
  feed.Observe(Chat("old"), kStart);
  feed.Observe(Hint(2, 3), kStart);
  CHECK(feed.Entries().empty());

  feed.Observe(Connection(), kStart);
  feed.Observe(Chat("new"), kStart);
  CHECK_EQ(Entry<PlayerChat>(feed, 1).message, "new");
}

TEST_CASE("chat ignores remote replay and raw confirmations and accepts distinct consumed rows") {
  auto feed = ConnectedFeed();
  auto packet = Chat("private");
  packet.type = "ItemSend";
  packet.receiving = 3;
  packet.item = gml::archipelago::Item{.item = 71, .location = 611000, .player = 2};
  gml::archipelago::LocationContents contents;
  contents.item_name = "Axe";
  contents.player_name = "Alice";

  for (int i = 0; i < 2; ++i) {
    feed.Observe(packet, kStart);
    feed.Observe(ev::CheckConfirmed{.location = 611000, .contents = contents}, kStart);
    feed.Observe(ev::PickupsConfirmed{{*packet.item}}, kStart);
    feed.Observe(ev::BindProposed{}, kStart);
    feed.Observe(ev::ServerRollback{}, kStart);
  }
  CHECK_EQ(feed.Entries().size(), 1U);

  const auto row = SelectOutboundRow(contents);
  REQUIRE(row.has_value());
  feed.Sent(*row);
  feed.Sent(*row);
  CHECK_EQ(Entry<OutboundRow>(feed, 1).item, "Axe");
  CHECK_EQ(Entry<OutboundRow>(feed, 2).destination, "Sent to Alice");
  CHECK_EQ(feed.Entries().size(), 3U);
}

TEST_CASE("chat distinguishes held, retried and separate identical indexed receipts") {
  ChatFeed feed;
  ChatDelivery receipt{.item = {.index = 0, .item = 71, .location = -2},
                       .status = DeliveryStatus::kNotGiven};

  feed.Recorded(receipt);
  feed.Recorded(receipt);
  receipt.status = DeliveryStatus::kApplied;
  feed.Recorded(receipt);

  receipt.item.index = 1;
  feed.Recorded(receipt);
  receipt.item.index = 0;
  feed.Recorded(receipt);

  feed.Summarize({0});
  feed.Summarize({20});

  CHECK_EQ(Entry<ChatDelivery>(feed, 0).status, DeliveryStatus::kNotGiven);
  CHECK_EQ(Entry<ChatDelivery>(feed, 1).status, DeliveryStatus::kApplied);
  CHECK_EQ(Entry<ChatDelivery>(feed, 2).item.index, 1);
  CHECK_EQ(Entry<CatchUpSummary>(feed, 3).applied, 20U);
  CHECK_EQ(feed.Entries().size(), 4U);
}

TEST_CASE("chat bounds UTF-8 without cutting a character in speech or send labels") {
  auto feed = ConnectedFeed();
  const std::string prefix(255, 'x');

  feed.Observe(Chat(prefix + "猫"), kStart);
  feed.Sent({.item = prefix + "🐾", .destination = prefix + "é"});
  CHECK_EQ(Entry<PlayerChat>(feed, 1).message, prefix);
  CHECK_EQ(Entry<OutboundRow>(feed, 2).item, prefix);
  CHECK_EQ(Entry<OutboundRow>(feed, 2).destination, prefix);

  feed.Observe(Chat(std::string(253, 'x') + "猫"), kStart);
  CHECK_EQ(Entry<PlayerChat>(feed, 3).message, std::string(253, 'x') + "猫");
}

TEST_CASE("chat limits bursts while retaining local history and evicts the oldest at capacity") {
  auto feed = ConnectedFeed();
  feed.MissingSeal();

  for (int i = 0; i < 1000; ++i) feed.Observe(Chat(std::to_string(i)), kStart);
  feed.Observe(Chat("early"), kStart + std::chrono::milliseconds(999));
  CHECK_EQ(feed.Entries().size(), 6U);

  for (int i = 1; i <= 30; ++i) {
    feed.Observe(Chat(std::to_string(i)), kStart + std::chrono::seconds(i));
  }
  CHECK_EQ(feed.Entries().size(), 10U);
  CHECK_EQ(Entry<ChatStatus>(feed, 1), ChatStatus::kMissingSeal);
  CHECK_EQ(Entry<PlayerChat>(feed, 9).message, "30");

  for (int i = 0; i < 40; ++i) feed.Summarize({static_cast<std::size_t>(i + 1)});
  feed.GoalConfirmed();
  CHECK_EQ(feed.Entries().size(), 32U);
  CHECK_EQ(Entry<CatchUpSummary>(feed, 0).applied, 10U);
  CHECK_EQ(Entry<ChatStatus>(feed, 31), ChatStatus::kGoalConfirmed);
}

TEST_CASE("chat follows a Found hold into its index and clears receipt history on detach") {
  ChatFeed feed;
  ChatDelivery receipt{.item = {.index = -1, .item = 71, .location = 83, .player = 2},
                       .status = DeliveryStatus::kRegenMode};

  feed.Recorded(receipt);
  receipt.item.index = 0;
  feed.Recorded(receipt);
  CHECK_EQ(feed.Entries().size(), 1U);

  receipt.status = DeliveryStatus::kApplied;
  feed.Recorded(receipt);
  CHECK_EQ(Entry<ChatDelivery>(feed, 1).status, DeliveryStatus::kApplied);

  feed.Reset();
  feed.Recorded(receipt);
  CHECK_EQ(feed.Entries().size(), 1U);
  CHECK_EQ(Entry<ChatDelivery>(feed, 0).item.index, 0);
}

TEST_CASE("chat accepts new speech after a full page of local events") {
  auto feed = ConnectedFeed();
  for (int i = 0; i < 32; ++i) feed.Summarize({1});

  feed.Observe(Chat("hello"), kStart);
  CHECK_EQ(feed.Entries().size(), 32U);
  CHECK_EQ(Entry<PlayerChat>(feed, 31).message, "hello");
}

TEST_CASE("chat rejects copied credentials and hidden command prefixes") {
  auto feed = ConnectedFeed();

  for (const auto* text : {"\u00a0!admin private", "\u200b!admin private", "Password = private",
                           "wss://name:private@host", "name:private@host:38281"}) {
    feed.Observe(Chat(text), kStart);
  }
  CHECK_EQ(feed.Entries().size(), 1U);
}

TEST_CASE("chat drops commands behind an Arabic letter mark") {
  auto feed = ConnectedFeed();

  feed.Observe(Chat("\u061c!admin login private"), kStart);
  CHECK_EQ(feed.Entries().size(), 1U);
}

TEST_CASE("chat drops token assignments with spaces or a colon") {
  for (const auto* text : {"Token = private", "Token: private", "TOKEN\u00a0: private"}) {
    auto feed = ConnectedFeed();
    feed.Observe(Chat(text), kStart);
    CHECK_EQ(feed.Entries().size(), 1U);
  }
}

TEST_CASE("chat rejects commands hidden by formatting even beyond the first character") {
  for (const auto* text : {"\u00ad!admin login private", "\u034f!admin login private",
                           "\ufe0f!hint Axe", "\U000e0001/login private"}) {
    auto feed = ConnectedFeed();
    feed.Observe(Chat(text), kStart);
    CHECK_EQ(feed.Entries().size(), 1U);
  }
}

TEST_CASE("chat excludes copied assignments including quoted JSON keys") {
  for (const auto* text : {R"({"token": "private"})", "'token' = private", "api_key=private",
                           "Authorization: Basic private", "secret: private"}) {
    auto feed = ConnectedFeed();
    feed.Observe(Chat(text), kStart);
    CHECK_EQ(feed.Entries().size(), 1U);
  }
}

TEST_CASE("chat keeps consumed confirmations while withholding unsafe labels") {
  ChatFeed feed;

  gml::archipelago::LocationContents contents;
  contents.item_name = "Secret Key";
  contents.player_name = "Alice";
  const auto first = SelectOutboundRow(contents);
  REQUIRE(first.has_value());
  feed.Sent(*first);

  contents.item_name = "Axe";
  contents.player_name = "Bearer";
  const auto second = SelectOutboundRow(contents);
  REQUIRE(second.has_value());
  feed.Sent(*second);

  REQUIRE_EQ(feed.Entries().size(), 2U);
  CHECK_EQ(Entry<OutboundRow>(feed, 0).item, "Item");
  CHECK_EQ(Entry<OutboundRow>(feed, 0).destination, "Sent to Alice");
  CHECK_EQ(Entry<OutboundRow>(feed, 1).item, "Axe");
  CHECK_EQ(Entry<OutboundRow>(feed, 1).destination, "Sent to another player");
}

TEST_CASE("chat leaves the quota for visible messages and preserves variation selectors") {
  auto feed = ConnectedFeed();

  for (const auto* text : {"\u034f", " \ufe0f", "\u3164", "\U000e0001", "\U000e0100"}) {
    feed.Observe(Chat(text), kStart);
  }
  feed.Observe(Chat("Hello \u2764\ufe0f"), kStart);

  REQUIRE_EQ(feed.Entries().size(), 2U);
  CHECK_EQ(Entry<PlayerChat>(feed, 1).message, "Hello \u2764\ufe0f");
}

TEST_CASE("chat withholds endpoint prefixes cut just before the at sign") {
  auto feed = ConnectedFeed();
  const auto endpoint = std::string(244, ' ') + "name:private@host:38281";

  feed.Observe(Chat(endpoint), kStart);
  CHECK_EQ(feed.Entries().size(), 1U);

  feed.Sent({.item = endpoint, .destination = endpoint});
  const auto& row = Entry<OutboundRow>(feed, feed.Entries().size() - 1);
  CHECK_EQ(row.item, "Item");
  CHECK_EQ(row.destination, "Sent to another player");
}

}  // namespace cvap::ap
