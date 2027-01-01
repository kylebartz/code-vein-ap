// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// What a player is told after Load Game or Continue, from the loaded character's own carrier
// (docs/scope.md, "Connection menus"): one field notice for a character Archipelago can't play,
// none for an eligible one.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include "doctest/doctest.h"
#include "gml/archipelago/items.h"

#include "ap/fake_runtime.h"
#include "ap/rig.h"
#include "ap/save_binding.h"
#include "archipelago/tests/fake_server.h"
#include "cv/events.h"
#include "cv/fake_game_thread.h"
#include "cv/flow.h"
#include "cv/save_record.h"
#include "support/fake_host.h"
#include "ue/game_thread.h"

namespace cvap {
namespace {

namespace fs = std::filesystem;
namespace archipelago = gml::archipelago;
using aptest::game;
using aptest::RuntimeFixture;
using aptest::Tick;

constexpr int32_t kSlot = 1;
constexpr std::string_view kOtherSeed = "OtherMultiworldSeed";
// The way back is the field menu's Quit Game and the title's Load list (research/save.md,
// "Verification after loading"), never the Mistle's save and return.
constexpr std::string_view kNoRecord =
    "Archipelago: No AP record. Quit to the title and load another or start a new Offline game.";
constexpr std::string_view kUnreadable =
    "Archipelago: This character's AP record can't be read. Quit to the title and load another.";
constexpr std::string_view kOtherRoom =
    "Archipelago: This character belongs to another room. Check your server or load another.";
constexpr std::string_view kOnline =
    "Archipelago: no checks in Online mode, bosses included. Quit to the title and choose "
    "Offline.";

// The saves folder beside an archipelago.cfg for `endpoint`: the rig's or a generated room's.
fs::path Install(const RuntimeFixture& fixture, const std::string& endpoint, bool rig) {
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  std::ofstream config(fixture.root / "archipelago.cfg");
  config << "server=" << endpoint << "\nslot=Vein\n" << (rig ? "checks=delivery-rig\n" : "");
  REQUIRE(config.good());
  return saves;
}

// A configured room whose server is down: nothing connects.
void StartOffline(const RuntimeFixture& fixture, bool rig = false) {
  fake::Server server;
  server.Stop();
  REQUIRE(ap::Start(Install(fixture, server.Url(), rig)));
}

cv::SaveRecord Record(std::string_view payload) {
  auto record = cv::EncodeSaveRecord(kSlot, payload);
  REQUIRE(record);
  return *record;
}

cv::SaveRecord Unbound() { return Record(archipelago::SaveBinding::Create().Encode()); }

cv::SaveRecord RigCarrier() {
  auto binding = archipelago::SaveBinding::Create();
  binding.seed = std::string(ap::kRigSeed);
  binding.slot = ap::kRigSlot;
  binding.slot_name = "Vein";
  return Record(binding.Encode());
}

void Load(const cv::SaveRecord& record) {
  test::OnGameThread([&](ue::GameThread token) { aptest::Enter(token, kSlot, record); });
}

void Ticks(int count) {
  for (int tick = 0; tick < count; ++tick) Tick();
}

void ToTitle() {
  test::OnGameThread([](ue::GameThread token) {
    game->field = false;
    game->title = true;
    cv::Emit(token,
             {.data = cv::SaveUnloaded{.via = "ToTitle_FromFieldAsHost_ViaQuitGameNormaly"}});
  });
  Tick();
}

bool Logged(std::string_view line) { return std::ranges::contains(test::Logged(), line); }

}  // namespace

TEST_CASE("a character without a record is told once per load that it isn't Archipelago's") {
  const RuntimeFixture fixture;
  const fake::Server server;
  REQUIRE(ap::Start(Install(fixture, server.Url(), true)));
  Load({});
  Ticks(40);
  CHECK_EQ(game->notices, std::vector<std::string>{std::string(kNoRecord)});
  CHECK_EQ(server.Count("Connect"), 0);

  Ticks(40);
  CHECK_EQ(game->notices.size(), 1);
  Load({});
  Ticks(40);
  CHECK_EQ(game->notices.size(), 2);
}

TEST_CASE("nothing is told without a config, for an eligible character or a first snapshot") {
  const RuntimeFixture fixture;
  SUBCASE("no archipelago.cfg") {
    const auto saves = fixture.root / "SaveGames";
    REQUIRE(fs::create_directories(saves));
    REQUIRE(ap::Start(saves));
    Load({});
  }
  SUBCASE("an unbound character") {
    StartOffline(fixture, true);
    Load(Unbound());
  }
  SUBCASE("a bound character of the configured room") {
    StartOffline(fixture, true);
    Load(RigCarrier());
  }
  SUBCASE("a new character before its first snapshot") {
    StartOffline(fixture, true);
    test::OnGameThread([](ue::GameThread token) {
      aptest::Enter(token, 2, {});
      Tick();
      game->field = false;
      cv::Emit(token, {.data = cv::NewGame{}});
      game->field = true;
    });
  }
  Ticks(40);
  CHECK(game->notices.empty());
}

TEST_CASE("only a definitively unreadable record is called unreadable") {
  const RuntimeFixture fixture;
  StartOffline(fixture, true);
  SUBCASE("a carrier whose payload is no binding") {
    Load(Record("not a binding"));
    Ticks(40);
    CHECK_EQ(game->notices, std::vector<std::string>{std::string(kUnreadable)});
  }
  SUBCASE("a carrier longer than any binding") {
    auto record = Unbound();
    record[std::u16string(cv::kSaveRecordLength)] = cv::kSaveRecordLimit + 1;
    Load(record);
    Ticks(40);
    CHECK_EQ(game->notices, std::vector<std::string>{std::string(kUnreadable)});
  }
  SUBCASE("a carrier invalidated by an interrupted write") {
    auto record = Unbound();
    record[std::u16string(cv::kSaveRecordLength)] = cv::kInvalidatedSaveRecordLength;
    Load(record);
    Ticks(40);
    CHECK(game->notices.empty());
  }
  SUBCASE("a slot lookup that fails, then recovers") {
    game->slot_known = false;
    Load(Unbound());
    Ticks(40);
    game->slot_known = true;
    REQUIRE(fake::WaitUntil([] {
      Tick();
      bool ready = false;
      test::OnGameThread([&](ue::GameThread token) { ready = ap::CharacterReady(token); });
      return ready;
    }));
    Ticks(40);
    CHECK(game->notices.empty());
  }
}

TEST_CASE("a character of another kind of room is told to check the server") {
  const RuntimeFixture fixture;
  StartOffline(fixture, false);  // a generated room's config, the rig's character
  Load(RigCarrier());
  Ticks(40);
  CHECK_EQ(game->notices, std::vector<std::string>{std::string(kOtherRoom)});
  Ticks(40);
  CHECK_EQ(game->notices.size(), 1);
}

TEST_CASE("a different room kind cannot connect or consume the saved room's receipts") {
  const RuntimeFixture fixture;
  bool rig = false;
  SUBCASE("a generated character under a rig config") { rig = false; }
  SUBCASE("a rig character under a generated config") { rig = true; }

  // The address, seed and slot are all right. Only the configured room kind is wrong.
  fake::Room room;
  room.seed = std::string(rig ? ap::kRigSeed : kOtherSeed);
  room.game = "Code Vein";
  room.slot_name = "Vein";
  room.players = {{1, "Vein"}, {2, "Script"}};
  room.games = {{1, "Code Vein"}, {2, "Code Vein"}};
  room.items = {{.index = 0,
                 .item = rig ? ap::kRigConsumable : 610005,
                 .location = rig ? 591002 : 611012,
                 .player = 2,
                 .flags = 0}};
  auto binding = archipelago::SaveBinding::Create();
  binding.seed = room.seed;
  binding.slot = room.slot;
  binding.slot_name = room.slot_name;
  const auto carrier = Record(binding.Encode());
  const fake::Server server(room);
  REQUIRE(ap::Start(Install(fixture, server.Url(), !rig)));
  Load(carrier);
  Ticks(40);
  CHECK_EQ(game->notices, std::vector<std::string>{std::string(kOtherRoom)});
  // An unsupported hold advances the carrier even without a grant.
  CHECK_FALSE(fake::WaitUntil(
      [&] {
        Tick();
        return game->table != carrier;
      },
      std::chrono::milliseconds(250)));
  CHECK_EQ(server.Connections(), 0);
  CHECK_EQ(server.Count("Connect"), 0);
  CHECK_EQ(game->grants, 0);
  CHECK_EQ(game->table, carrier);
  CHECK_EQ(game->notices.size(), 1);
}

TEST_CASE("a config for another seed is told once, and not after the room is fixed") {
  const RuntimeFixture fixture;
  fake::Server server;
  // The rig's room (tools/README.md) under another seed.
  server.WithRoom([](fake::Room& room) {
    room.seed = std::string(kOtherSeed);
    room.game = "Code Vein";
    room.slot_name = "Vein";
    room.players = {{1, "Vein"}, {2, "Script"}};
    room.games = {{1, "Code Vein"}, {2, "Code Vein"}};
  });
  test::Logged().clear();
  REQUIRE(ap::Start(Install(fixture, server.Url(), true)));
  const auto carrier = RigCarrier();

  SUBCASE("told in the field") {
    Load(carrier);
    REQUIRE(fake::WaitUntil([] {
      Tick();
      return !game->notices.empty();
    }));
    Ticks(40);
    CHECK_EQ(game->notices, std::vector<std::string>{std::string(kOtherRoom)});
    CHECK_EQ(server.Count("Connect"), 0);
    CHECK_EQ(game->table, carrier);
  }
  SUBCASE("a connection recovered before the field can show it") {
    game->indicator_ready = false;
    Load(carrier);
    REQUIRE(fake::WaitUntil([] {
      Tick();
      return Logged("error: Archipelago: this character belongs to a different room seed");
    }));
    server.WithRoom([](fake::Room& room) { room.seed = std::string(ap::kRigSeed); });
    server.Drop();
    REQUIRE(fake::WaitUntil([] {
      Tick();
      return Logged("info: Archipelago: connected as slot 1");
    }));
    game->indicator_ready = true;
    Ticks(40);
    CHECK(game->notices.empty());
  }
}

TEST_CASE("a notice still waiting for the field is dropped when its load ends") {
  const RuntimeFixture fixture;
  StartOffline(fixture, true);
  game->indicator_ready = false;
  Load({});
  Ticks(40);
  REQUIRE(game->notices.empty());

  SUBCASE("the player returns to the title") { ToTitle(); }
  SUBCASE("another character loads") { Load(Unbound()); }
  SUBCASE("the same character loads again, now bound") { Load(RigCarrier()); }
  SUBCASE("a new game starts") {
    test::OnGameThread([](ue::GameThread token) { cv::Emit(token, {.data = cv::NewGame{}}); });
  }
  game->indicator_ready = true;
  Ticks(80);
  CHECK(game->notices.empty());
}

TEST_CASE("an Online load keeps its own warning and gets no second notice") {
  const RuntimeFixture fixture;
  StartOffline(fixture, true);
  game->offline = false;
  Load({});
  Ticks(80);
  CHECK_EQ(game->notices, std::vector<std::string>{std::string(kOnline)});
}

}  // namespace cvap
