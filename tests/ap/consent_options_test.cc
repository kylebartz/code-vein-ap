// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

#include "doctest/doctest.h"
#include "gml/archipelago/items.h"

#include "ap/connection_panel.h"
#include "ap/fake_runtime.h"
#include "ap/generated.h"
#include "ap/save_binding.h"
#include "archipelago/tests/fake_server.h"
#include "cv/connection_panel.h"
#include "cv/fake_game_thread.h"
#include "cv/pickups.h"
#include "cv/pointer_receiver.h"
#include "cv/save_record.h"
#include "shared-data/shared_data.h"
#include "support/fake_host.h"
#include "ue/game_thread.h"

namespace cvap {
namespace {

using aptest::game;
using aptest::Tick;

// The apworld's fill_slot_data and a one-player Connected (the fake server's default omits
// slot data). Oliver's Seal is absent from the player's inventory in both rooms.
void ServeOptions(fake::Server& server, bool enabled, bool no_partner) {
  server.WithRoom([](fake::Room& room) {
    room.game = "Code Vein";
    room.slot_name = "Vein";
    room.players = {{1, "Vein"}};
    room.games = {{1, "Code Vein"}};
    room.locations[611003] = {.item = 610001, .receiver = 1};
  });
  const fake::json options = {{"slot_data_version", 1},
                              {"data_version", shared_data::kDataVersion},
                              {"goal", std::string(shared_data::kGoal)},
                              {"partner", no_partner ? "none" : "vanilla"},
                              {"features", {{"extra_pickups", enabled}, {"oliver_seal", enabled}}}};
  server.SetHook([options](fake::Conn& conn, const fake::json& command) {
    if (command.value("cmd", "") != "Connect") return false;
    const fake::json player = {
        {"team", 0}, {"slot", 1}, {"alias", "Vein"}, {"name", "Vein"}, {"class", "NetworkPlayer"}};
    const fake::json slot = {{"name", "Vein"},
                             {"game", "Code Vein"},
                             {"type", 1},
                             {"group_members", fake::json::array()},
                             {"class", "NetworkSlot"}};
    conn.Send(fake::json::array({{{"cmd", "Connected"},
                                  {"team", 0},
                                  {"slot", 1},
                                  {"players", {player}},
                                  {"missing_locations", {611003}},
                                  {"checked_locations", fake::json::array()},
                                  {"slot_data", options},
                                  {"slot_info", {{"1", slot}}},
                                  {"hint_points", 0}}}));
    return true;
  });
}

cv::GroundAward CoinAward() {
  // Locker Coin, data/catalog.json.
  const auto coin = std::ranges::find(
      game->ground_rules, std::string_view("FieldTrigger_Item_C11_12"), &cv::GroundRule::actor);
  REQUIRE(coin != game->ground_rules.end());
  return coin->award;
}

ap::OliverEntry Entry() {
  auto entry = ap::OliverEntry::kUnknown;
  test::OnGameThread([&](ue::GameThread token) { entry = ap::OliverEntryFor(token); });
  return entry;
}

void LoadUnbound(const aptest::RuntimeFixture& fixture, const std::string& endpoint,
                 std::string_view password = {}) {
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(std::filesystem::create_directories(saves));
  {
    std::ofstream config(fixture.root / "archipelago.cfg");
    config << "server=" << endpoint << "\nslot=Vein\n";
    if (!password.empty()) config << "password=" << password << "\n";
    REQUIRE(config.good());
  }
  REQUIRE(ap::Start(saves));
  constexpr int32_t kSlot = 2;
  const auto record = cv::EncodeSaveRecord(kSlot, gml::archipelago::SaveBinding::Create().Encode());
  REQUIRE(record.has_value());
  game->buddy = 1;  // Yakumo, a chosen partner (Dumper-7 ECharacterActionNPCType).
  test::OnGameThread([&](ue::GameThread token) { aptest::Enter(token, kSlot, record.value()); });
  REQUIRE(fake::WaitUntil([] {
    Tick();
    bool ready = false;
    test::OnGameThread([&](ue::GameThread token) { ready = ap::CharacterReady(token); });
    return ready;
  }));
}

}  // namespace

TEST_CASE(
    "a delayed Yes activates the room's Coin, Oliver, partner and goal without reconnecting") {
  bool enabled = false;
  SUBCASE("Coin and Seal on, no partner") { enabled = true; }
  SUBCASE("Coin and Seal off, vanilla partner") {}

  const aptest::RuntimeFixture fixture;
  fake::Server server;
  ServeOptions(server, enabled, enabled);
  LoadUnbound(fixture, server.Url());
  test::Logged().clear();
  aptest::ConnectUnbound(server.Url());
  const auto shown = aptest::AwaitOffer();

  // Let the handshake finish and all queued work run while the player reads the offer.
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(test::Logged(),
                                 std::string("info: Archipelago: connected as slot 1"));
  }));
  for (int frame = 0; frame < 60; ++frame) Tick();
  CHECK_EQ(CoinAward(), cv::GroundAward::kRefuse);
  CHECK_EQ(Entry(), ap::OliverEntry::kUnknown);
  CHECK(game->arena_closed);
  CHECK_EQ(game->partner_resets, 0);

  test::OnGameThread(
      [&](ue::GameThread token) { REQUIRE(ap::ConfirmBindOffer(token, shown).has_value()); });
  for (int frame = 0; frame < 60; ++frame) Tick();
  CHECK_EQ(CoinAward(), enabled ? cv::GroundAward::kReplace : cv::GroundAward::kVanilla);
  CHECK_EQ(Entry(), enabled ? ap::OliverEntry::kSealMissing : ap::OliverEntry::kOpen);
  CHECK_EQ(game->arena_closed, enabled);
  CHECK_EQ(game->partner_resets, enabled ? 1 : 0);

  // MultiServer 0.6.8 on_goal_achieved identifies the winner by team and slot.
  server.Send(fake::json::array({{{"cmd", "PrintJSON"},
                                  {"type", "Goal"},
                                  {"team", 0},
                                  {"slot", 1},
                                  {"data", {{{"text", "Vein reached the goal"}}}}}}));
  CHECK(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(game->notices, std::string("Archipelago goal complete!"));
  }));
  CHECK_EQ(server.Count("Connect"), 1);
}

#ifdef CVAP_DEV
TEST_CASE("Stats disconnects once when the generated room lacks slot data") {
  const aptest::RuntimeFixture fixture;
  fake::Server server;
  ServeOptions(server, false, true);
  server.SetHook({});  // The default Connected omits slot data.
  test::Logged().clear();
  LoadUnbound(fixture, server.Url());
  const auto record = game->table;

  test::OnGameThread([&](ue::GameThread thread) {
    using enum cv::ActionEvent;
    const auto caption = ap::ReadStatsPreview(thread);
    REQUIRE(caption.actions);
    const auto send = [&](cv::ActionEvent event) {
      const auto view =
          caption.actions(thread, {.owner = {.generation = 1, .selection = 1, .focus = 1},
                                   .event = event,
                                   .target = cv::SettingsAction::kConnect,
                                   .control = 1,
                                   .batch = 1});
      REQUIRE(view);
      return *view;
    };

    REQUIRE(send(kShow).connect);
    REQUIRE(send(kPressed).connect);
    REQUIRE(send(kReleased).connect);
    REQUIRE(send(kClicked).cancel_bind);

    const auto disconnects = [] {
      return std::ranges::count_if(test::Logged(), [](const auto& line) {
        return line.contains("Archipelago: disconnect requested");
      });
    };
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      return disconnects() > 0 && server.OpenConnections() == 0;
    }));

    const auto refused = send(kRefresh);
    CHECK_EQ(refused.message, u"Room or slot refused");
    CHECK(refused.connect);
    CHECK_FALSE(refused.confirm_bind);
    REQUIRE(send(kHide).message.empty());
    CHECK_EQ(disconnects(), 1);
    CHECK_EQ(game->table, record);
  });
}

TEST_CASE("Stats binds Vein only after approving the generated trial's offer") {
  // Only the handshake settings of the seed 140114 trial, not its placements.
  const aptest::RuntimeFixture fixture;
  fake::Server server;
  ServeOptions(server, false, true);
  server.WithRoom([](fake::Room& room) { room.seed = "33583080539547898152"; });
  test::Logged().clear();
  LoadUnbound(fixture, server.Url(), "dummy-secret");
  const auto record = game->table;
  test::OnGameThread([&](ue::GameThread thread) {
    using enum cv::SettingsAction;
    using enum cv::ActionEvent;
    const auto caption = ap::ReadStatsPreview(thread);
    REQUIRE(caption.actions);
    const cv::PointerOwner owner{.generation = 1, .selection = 1, .focus = 1};
    const auto send = [&](cv::ActionEvent event, cv::SettingsAction target = kConnect) {
      const auto view = caption.actions(thread, {.owner = owner,
                                                 .event = event,
                                                 .target = target,
                                                 .control = 1 + static_cast<uint64_t>(target),
                                                 .batch = 2});
      REQUIRE(view);
      CHECK_FALSE(view->message.contains(u"dummy-secret"));
      CHECK_FALSE(view->offer.contains(u"dummy-secret"));
      return *view;
    };
    REQUIRE(send(kShow).connect);
    REQUIRE(send(kPressed).connect);
    REQUIRE(send(kReleased).connect);
    REQUIRE(send(kClicked).cancel_bind);
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      return send(kRefresh).confirm_bind;
    }));
    CHECK_EQ(send(kRefresh).offer,
             u"Seed   33583080539547898152\nSlot   Vein\nChecks to merge   0");
    for (int frame = 0; frame < 60; ++frame) Tick();
    CHECK_EQ(game->table, record);
    CHECK_EQ(CoinAward(), cv::GroundAward::kRefuse);
    CHECK_EQ(ap::OliverEntryFor(thread), ap::OliverEntry::kUnknown);
    CHECK_EQ(game->partner_resets, 0);
    REQUIRE(send(kPressed, kYes).confirm_bind);
    REQUIRE(send(kReleased, kYes).confirm_bind);
    CHECK_EQ(game->table, record);
    CHECK_EQ(send(kClicked, kYes).message, u"Character bound");
    REQUIRE(send(kHide).message.empty());
    const auto payload = cv::DecodeSaveRecord(2, game->table);
    REQUIRE(payload);
    REQUIRE(payload->has_value());
    const auto binding = gml::archipelago::SaveBinding::Decode(payload->value());
    REQUIRE(binding.has_value());
    CHECK_EQ(binding->seed, "33583080539547898152");
    CHECK_EQ(binding->slot_name, "Vein");
    CHECK_FALSE(payload->value().contains("dummy-secret"));
  });
  for (int frame = 0; frame < 60; ++frame) Tick();
  CHECK_EQ(server.Count("Connect"), 1);
  const auto commands = server.Commands("Connect");
  REQUIRE_EQ(commands.size(), 1);
  CHECK_EQ(commands.front().at("password"), "dummy-secret");
  CHECK_EQ(CoinAward(), cv::GroundAward::kVanilla);
  CHECK_EQ(Entry(), ap::OliverEntry::kOpen);
  CHECK_EQ(game->partner_resets, 1);
  CHECK(std::ranges::none_of(test::Logged(),
                             [](const auto& line) { return line.contains("dummy-secret"); }));
}
#endif
}  // namespace cvap
