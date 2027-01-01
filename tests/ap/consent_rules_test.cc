// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Check placements stay in the world until the player confirms. Bound offline play and
// vanilla characters retain their usual awards.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "doctest/doctest.h"
#include "gml/archipelago/check_log.h"
#include "gml/archipelago/items.h"

#include "ap/fake_runtime.h"
#include "ap/generated.h"
#include "ap/rig.h"
#include "ap/save_binding.h"
#include "archipelago/tests/fake_server.h"
#include "cv/arena_gate.h"
#include "cv/events.h"
#include "cv/fake_game_thread.h"
#include "cv/pickups.h"
#include "cv/save_record.h"
#include "ue/game_thread.h"

namespace cvap {
namespace {

namespace fs = std::filesystem;
namespace archipelago = gml::archipelago;
using aptest::game;
using aptest::RuntimeFixture;
using aptest::Tick;

constexpr int32_t kSlot = 1;
constexpr std::string_view kGeneratedSeed = "77777777777777777777";
// The four refusal reasons cv/pickups.cc caches for the process (check_recovery.cc,
// save_binding.h).
const std::set<std::u16string> kCachedReasons = {
    u"Archipelago: the room's settings aren't available yet. Connect to the room to take this "
    u"item.",
    u"Archipelago can't record this check right now. The item stays here.",
    u"Archipelago: this character belongs to another kind of room. The item stays here.",
    u"Archipelago: no checks in Online mode, bosses included. Quit to the title and choose "
    u"Offline."};
const std::u16string kConnectReason =
    u"Archipelago: the room's settings aren't available yet. Connect to the room to take this "
    u"item.";

fs::path Install(const RuntimeFixture& fixture, const std::string& endpoint, bool rig) {
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  std::ofstream config(fixture.root / "archipelago.cfg");
  config << "server=" << endpoint << "\nslot=Vein\n" << (rig ? "checks=delivery-rig\n" : "");
  REQUIRE(config.good());
  return saves;
}

cv::SaveRecord Record(const archipelago::SaveBinding& binding) {
  auto record = cv::EncodeSaveRecord(kSlot, binding.Encode());
  REQUIRE(record);
  return *record;
}

archipelago::SaveBinding Bound(std::string_view seed, int slot) {
  auto binding = archipelago::SaveBinding::Create();
  binding.seed = std::string(seed);
  binding.slot = slot;
  binding.slot_name = "Vein";
  return binding;
}

void Load(const cv::SaveRecord& record) {
  test::OnGameThread([&](ue::GameThread token) { aptest::Enter(token, kSlot, record); });
}

void Ticks(int count) {
  for (int tick = 0; tick < count; ++tick) Tick();
}

// Every published ground and chest rule.
std::vector<cv::GroundRule> Rules() {
  std::vector<cv::GroundRule> rules = game->ground_rules;
  for (const auto& chest : game->chest_rules) {
    if (chest) rules.push_back(*chest);
  }
  return rules;
}

// The game honoring each rule once: a replaced award is withheld and its hold evidence emitted
// (cv/pickups.h, cv/chests.h). Returns how many awards were withheld.
int TakeEverything() {
  int withheld = 0;
  test::OnGameThread([&](ue::GameThread token) {
    for (const auto& rule : game->ground_rules) {
      if (rule.award != cv::GroundAward::kReplace) continue;
      ++withheld;
      cv::Emit(token, {.data = cv::PickupEvidence{.actor = std::string(rule.actor),
                                                  .level = std::string(rule.level),
                                                  .held = true,
                                                  .persistent = true}});
    }
    for (const auto& chest : game->chest_rules) {
      if (!chest || chest->award != cv::GroundAward::kReplace) continue;
      ++withheld;
      cv::Emit(token, {.data = cv::ChestOpened{.actor = std::string(chest->actor),
                                               .level = std::string(chest->level),
                                               .package = {},
                                               .hold_name = "State",
                                               .hold_value = true,
                                               .contents = {},
                                               .flags = {},
                                               .award_withheld = true}});
    }
  });
  Ticks(10);
  return withheld;
}

// Whether the character's unbound log holds any of the catalog's checks, read as the library does.
bool AnyUnboundCheck(const fs::path& saves, std::string_view save_id) {
  const auto path = saves / "archipelago" / archipelago::CheckLog::UnboundFileName(save_id);
  if (!fs::exists(path)) return false;
  archipelago::CheckLog log;
  REQUIRE(log.Open(path, {.seed = {}, .slot_name = {}, .save_id = std::string(save_id)}) ==
          archipelago::CheckLog::OpenResult::kOpened);
  return std::ranges::any_of(ap::ReportedPlacements(), [&](ap::Ground placement) {
    return log.HasCheck(ap::GroundLocation(placement));
  });
}

}  // namespace

TEST_CASE("before consent every check placement of the catalog is refused in place") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.Stop();
  const auto saves = Install(fixture, server.Url(), false);
  REQUIRE(ap::Start(saves));
  const auto unbound = archipelago::SaveBinding::Create();
  Load(Record(unbound));
  Ticks(10);

  REQUIRE_EQ(game->ground_rules.size(), 27);
  int chests = 0;
  for (const auto& chest : game->chest_rules) chests += chest ? 1 : 0;
  REQUIRE_EQ(chests, 6);
  // The Coin included (its setting unknown), the extra block's placements and the later chests.
  for (const auto& rule : Rules()) {
    CAPTURE(rule.actor);
    CHECK_EQ(rule.award, cv::GroundAward::kRefuse);
    CHECK_EQ(std::u16string(rule.reason), kConnectReason);
  }
  CHECK_EQ(TakeEverything(), 0);
  CHECK_FALSE(AnyUnboundCheck(saves, unbound.save_id));
  // Oliver's arena stays closed while the character isn't bound.
  CHECK(game->arena_closed);
}

TEST_CASE("the rig's unbound character: Add4 refused, the rest vanilla as before") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.Stop();
  REQUIRE(ap::Start(Install(fixture, server.Url(), true)));
  Load(Record(archipelago::SaveBinding::Create()));
  Ticks(10);
  int refused = 0;
  for (const auto& rule : Rules()) {
    if (rule.award == cv::GroundAward::kRefuse) ++refused;
    CHECK_NE(rule.award, cv::GroundAward::kReplace);
  }
  CHECK_EQ(refused, 1);
  CHECK_EQ(TakeEverything(), 0);
}

TEST_CASE("an unbound character does not connect from archipelago.cfg by itself") {
  const RuntimeFixture fixture;
  fake::Server server;
  REQUIRE(ap::Start(Install(fixture, server.Url(), true)));
  Load(Record(archipelago::SaveBinding::Create()));
  // The connection is asynchronous: give it real time to open.
  CHECK_FALSE(fake::WaitUntil(
      [&] {
        Tick();
        return server.Connections() > 0;
      },
      std::chrono::milliseconds(1500)));
  CHECK_EQ(server.Count("Connect"), 0);
}

TEST_CASE("Oliver's guard still withholds if his arena can't be closed") {
  // Recorded as a gap, never as solved: a boss can't be refused at his reward (bosses.md).
  const RuntimeFixture fixture;
  fake::Server server;
  server.Stop();
  REQUIRE(ap::Start(Install(fixture, server.Url(), false)));
  game->arena = cv::ArenaGate::kInFight;
  Load(Record(archipelago::SaveBinding::Create()));
  Ticks(10);
  CHECK_FALSE(game->arena_closed);
  if (!game->boss_rule) {
    FAIL("the fallback must guard Oliver");
    return;
  }
  CHECK(game->boss_rule->keep_check != nullptr);
}

TEST_CASE("bound offline play and vanilla characters are unchanged") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.Stop();
  REQUIRE(ap::Start(Install(fixture, server.Url(), false)));
  SUBCASE("a bound character offline still takes its checks") {
    Load(Record(Bound(kGeneratedSeed, kSlot)));
    Ticks(10);
    CHECK(std::ranges::any_of(Rules(), [](const cv::GroundRule& rule) {
      return rule.award == cv::GroundAward::kReplace;
    }));
  }
  SUBCASE("a character without a record stays vanilla") {
    Load({});
    Ticks(10);
    for (const auto& rule : Rules()) CHECK_EQ(rule.award, cv::GroundAward::kVanilla);
  }
}

TEST_CASE("every reason published in any state is one of the four the pickups cache holds") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.Stop();
  REQUIRE(ap::Start(Install(fixture, server.Url(), false)));
  std::set<std::u16string> seen;
  const auto collect = [&] {
    for (const auto& rule : Rules()) {
      if (!rule.reason.empty()) seen.emplace(rule.reason);
    }
  };
  collect();  // before any attachment
  Load(Record(archipelago::SaveBinding::Create()));
  Ticks(5);
  collect();  // unbound, before consent
  Load(Record(Bound(std::string(ap::kRigSeed), ap::kRigSlot)));
  Ticks(5);
  collect();  // another kind of room
  game->offline = false;
  Load(Record(Bound(kGeneratedSeed, kSlot)));
  Ticks(5);
  collect();  // Online
  game->offline = true;
  game->session_busy = true;
  Load(Record(Bound(kGeneratedSeed, kSlot)));
  Ticks(5);
  collect();  // bound, busy session
  for (const auto& reason : seen) CHECK(kCachedReasons.contains(reason));
  CHECK_LE(seen.size(), 4);
}

}  // namespace cvap
