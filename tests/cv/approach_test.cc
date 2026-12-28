// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/approach.h"

#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "doctest/doctest.h"

#include "base/error.h"
#include "cv/fake_game_thread.h"
#include "cv/positioning.h"
#include "ue/game_thread.h"

namespace cvap {
namespace {

using cv::ApproachPoint;
using cv::PlacementState;
using cv::PointStatus;
using cv::Vector;

constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

// The Coin and the first chest at their live locations (#75's snapshot, research/engine.md).
constexpr Vector kCoin{.x = -15898.6F, .y = -3923.0F, .z = 38304.4F};

struct Expected {
  std::string_view name;
  std::string_view anchor;
  std::optional<cv::PlacementKind> target;
  std::string_view arena;
};

TEST_CASE("the first points name #134's targets by their placement keys") {
  // The keys and kinds of research/checks-rcu.md; Oliver's are the census's.
  const std::array<Expected, 3> expected = {{
      {.name = "coin",
       .anchor = "St02_Underpass_GameBP.FieldTrigger_Item_C11_12",
       .target = cv::PlacementKind::kGround,
       .arena = {}},
      {.name = "heavy-axe-chest",
       .anchor = "St02_Underpass_GameBP.BP_ItemBox2_1139",
       .target = cv::PlacementKind::kChest,
       .arena = {}},
      // Oliver's west approach: its wall and his arena, in the Enemy level (the census).
      {.name = "oliver-outside",
       .anchor = "St02_Underpass_Enemy.BossWall_Block01_2",
       .target = std::nullopt,
       .arena = "St02_Underpass_Enemy.BP_BossArea_St02"},
  }};
  for (const Expected& want : expected) {
    const Result<const ApproachPoint*> point = cv::FindApproachPoint(want.name);
    REQUIRE(point);
    CHECK_EQ((*point)->anchor, want.anchor);
    CHECK_EQ((*point)->target, want.target);
    CHECK_EQ((*point)->arena, want.arena);
  }
  CHECK_EQ(cv::ApproachPoints().size(), expected.size());
}

struct Calibrated {
  std::string_view name;
  Vector anchor;
  Vector destination;
};

TEST_CASE("only the Coin and the first chest move the player, where the game put it") {
  // The anchors and the arrivals read in the game on 2026-12-28 (research/engine.md, "Positions
  // and approach points"): each goto landed exactly where it asked, its target untouched.
  const std::array<Calibrated, 2> calibrated = {{
      {.name = "coin",
       .anchor = kCoin,
       .destination = {.x = -15898.6F, .y = -3923.0F, .z = 38391.4F}},
      {.name = "heavy-axe-chest",
       .anchor = {.x = -18204.0F, .y = -8727.0F, .z = 38287.0F},
       .destination = {.x = -18105.0F, .y = -8727.0F, .z = 38390.0F}},
  }};
  for (const Calibrated& want : calibrated) {
    CAPTURE(want.name);
    const Result<const ApproachPoint*> point = cv::FindApproachPoint(want.name);
    REQUIRE(point);
    CHECK_EQ((*point)->status, PointStatus::kVerified);
    const Result<Vector> destination = cv::ApproachDestination(**point, want.anchor);
    REQUIRE(destination);
    CHECK_EQ(destination->x, doctest::Approx(want.destination.x));
    CHECK_EQ(destination->y, doctest::Approx(want.destination.y));
    CHECK_EQ(destination->z, doctest::Approx(want.destination.z));
  }

  // Oliver's west approach stays refused: no offset, never calibrated (no verified world point
  // outside it is known).
  const Result<const ApproachPoint*> oliver = cv::FindApproachPoint("oliver-outside");
  REQUIRE(oliver);
  CHECK_EQ((*oliver)->status, PointStatus::kUnverified);
  const Result<Vector> refused = cv::ApproachDestination(**oliver, kCoin);
  REQUIRE_FALSE(refused);
  CHECK_NE(refused.error().message.find("has no calibrated offset"), std::string::npos);
}

TEST_CASE("an unverified point is refused even with an offset") {
  const ApproachPoint point{.name = "test",
                            .anchor = "World.Actor",
                            .target = std::nullopt,
                            .offset = Vector{.x = 0, .y = 0, .z = 87},
                            .status = PointStatus::kUnverified,
                            .evidence = "",
                            .arena = {}};
  const Result<Vector> destination = cv::ApproachDestination(point, kCoin);
  REQUIRE_FALSE(destination);
  CHECK_NE(destination.error().message.find("is not verified in the game"), std::string::npos);
}

TEST_CASE("a verified point is its offset from the anchor's live location") {
  const ApproachPoint point{.name = "test",
                            .anchor = "World.Actor",
                            .target = std::nullopt,
                            .offset = Vector{.x = 99, .y = 0, .z = 103},
                            .status = PointStatus::kVerified,
                            .evidence = "",
                            .arena = {}};
  const Result<Vector> destination = cv::ApproachDestination(point, kCoin);
  REQUIRE(destination);
  CHECK_EQ(destination->x, doctest::Approx(-15799.6F));
  CHECK_EQ(destination->y, doctest::Approx(-3923.0F));
  CHECK_EQ(destination->z, doctest::Approx(38407.4F));
}

TEST_CASE("an offset out of bounds or a location that isn't a number is refused") {
  ApproachPoint point{.name = "test",
                      .anchor = "World.Actor",
                      .target = std::nullopt,
                      .offset = Vector{.x = 0, .y = 1001, .z = 0},
                      .status = PointStatus::kVerified,
                      .evidence = "",
                      .arena = {}};
  CHECK_FALSE(cv::ApproachDestination(point, kCoin));
  point.offset = Vector{.x = 0, .y = 1000, .z = 0};
  CHECK(cv::ApproachDestination(point, kCoin));
  point.offset = Vector{.x = kNaN, .y = 0, .z = 0};
  CHECK_FALSE(cv::ApproachDestination(point, kCoin));
  point.offset = Vector{};
  CHECK_FALSE(cv::ApproachDestination(point, Vector{.x = 0, .y = kNaN, .z = 0}));
  point.offset = std::nullopt;
  CHECK_FALSE(cv::ApproachDestination(point, kCoin));
}

TEST_CASE("an unknown point is refused with the names there are") {
  const Result<const ApproachPoint*> unknown = cv::FindApproachPoint("Coin");
  REQUIRE_FALSE(unknown);
  CHECK_EQ(unknown.error().message,
           "no approach point named Coin (there are: coin, heavy-axe-chest, oliver-outside)");
  CHECK_FALSE(cv::FindApproachPoint(""));
  CHECK_FALSE(cv::FindApproachPoint("-15898 -3923 38304"));
}

using cv::PlacementKind;
using cv::TargetReading;

constexpr ApproachPoint kGroundPoint{.name = "coin",
                                     .anchor = "World.Coin",
                                     .target = PlacementKind::kGround,
                                     .offset = Vector{.x = 0, .y = 0, .z = 87},
                                     .status = PointStatus::kVerified,
                                     .evidence = "",
                                     .arena = {}};
constexpr ApproachPoint kLandmark{.name = "outside",
                                  .anchor = "World.Arena",
                                  .target = std::nullopt,
                                  .offset = Vector{.x = 0, .y = 0, .z = 87},
                                  .status = PointStatus::kVerified,
                                  .evidence = "",
                                  .arena = {}};

constexpr TargetReading Ground(PlacementState state) {
  return {.kind = PlacementKind::kGround, .state = state};
}

TEST_CASE("a check's target must read as its kind with a known state before the move") {
  CHECK(cv::CheckTargetBefore(kGroundPoint, Ground(PlacementState::kUntouched)));
  // A taken item or an opened chest can be revisited.
  CHECK(cv::CheckTargetBefore(kGroundPoint, Ground(PlacementState::kTaken)));

  const Result<void> unavailable =
      cv::CheckTargetBefore(kGroundPoint, Ground(PlacementState::kUnavailable));
  REQUIRE_FALSE(unavailable);
  CHECK_EQ(unavailable.error().message, "coin: the target's state is unavailable");

  const Result<void> absent = cv::CheckTargetBefore(kGroundPoint, std::nullopt);
  REQUIRE_FALSE(absent);
  CHECK_EQ(absent.error().message,
           "coin: the target should be a ground item, it reads as not a placement");

  const TargetReading chest{.kind = PlacementKind::kChest, .state = PlacementState::kUntouched};
  CHECK_FALSE(cv::CheckTargetBefore(kGroundPoint, chest));

  CHECK(cv::CheckTargetBefore(kLandmark, std::nullopt));
  CHECK_FALSE(cv::CheckTargetBefore(kLandmark, Ground(PlacementState::kUntouched)));
}

TEST_CASE("a target that changed or became unreadable after the move is reported, both readings") {
  CHECK(cv::CheckTargetAfter(kGroundPoint, Ground(PlacementState::kUntouched),
                             Ground(PlacementState::kUntouched)));
  CHECK(cv::CheckTargetAfter(kGroundPoint, Ground(PlacementState::kTaken),
                             Ground(PlacementState::kTaken)));
  CHECK(cv::CheckTargetAfter(kLandmark, std::nullopt, std::nullopt));

  const Result<void> taken = cv::CheckTargetAfter(kGroundPoint, Ground(PlacementState::kUntouched),
                                                  Ground(PlacementState::kTaken));
  REQUIRE_FALSE(taken);
  CHECK_EQ(taken.error().message,
           "coin: the target was ground item untouched before the move and is ground item taken "
           "after it");

  const Result<void> unreadable = cv::CheckTargetAfter(
      kGroundPoint, Ground(PlacementState::kUntouched), Ground(PlacementState::kUnavailable));
  REQUIRE_FALSE(unreadable);
  CHECK_EQ(unreadable.error().message,
           "coin: the target was ground item untouched before the move and is ground item state "
           "unavailable after it");

  const Result<void> gone =
      cv::CheckTargetAfter(kGroundPoint, Ground(PlacementState::kUntouched), std::nullopt);
  REQUIRE_FALSE(gone);
  CHECK_EQ(gone.error().message,
           "coin: the target was ground item untouched before the move and is not a placement "
           "after it");
}

using cv::ArenaObservation;
using cv::ArenaReading;

TEST_CASE("a key must name exactly one loaded actor") {
  CHECK(cv::CheckUnique(kGroundPoint, "World.Coin", 1));
  CHECK_FALSE(cv::CheckUnique(kGroundPoint, "World.Coin", 0));
  const Result<void> ambiguous = cv::CheckUnique(kGroundPoint, "World.Coin", 2);
  REQUIRE_FALSE(ambiguous);
  CHECK_EQ(ambiguous.error().message, "coin: World.Coin names 2 loaded actors");
}

constexpr ApproachPoint kGuarded{.name = "outside",
                                 .anchor = "World.Wall",
                                 .target = std::nullopt,
                                 .offset = Vector{.x = -500, .y = 0, .z = 0},
                                 .status = PointStatus::kVerified,
                                 .evidence = "",
                                 .arena = "World.Arena"};

// EBossAreaPhase: PrePhase1 0, Phase1 1 (research/bosses.md).
constexpr ArenaReading kNotStarted{.active = false, .defeated = false, .phase = 0};

ArenaObservation Arena(std::optional<ArenaReading> reading, uintptr_t object = 0x1000) {
  return {.object = object, .reading = reading};
}

TEST_CASE("a guarded arena must be loaded, readable, inactive, undefeated and in PrePhase1") {
  CHECK(cv::CheckArenaBefore(kGuarded, Arena(kNotStarted)));
  CHECK(cv::CheckArenaBefore(kGroundPoint, std::nullopt));

  CHECK_FALSE(cv::CheckArenaBefore(kGuarded, std::nullopt));
  CHECK_FALSE(cv::CheckArenaBefore(kGuarded, Arena(std::nullopt)));
  CHECK_FALSE(cv::CheckArenaBefore(
      kGuarded, Arena(ArenaReading{.active = false, .defeated = true, .phase = 0})));
  CHECK_FALSE(cv::CheckArenaBefore(
      kGuarded, Arena(ArenaReading{.active = false, .defeated = false, .phase = 1})));
  const Result<void> started = cv::CheckArenaBefore(
      kGuarded, Arena(ArenaReading{.active = true, .defeated = false, .phase = 0}));
  REQUIRE_FALSE(started);
  CHECK_EQ(started.error().message,
           "outside: needs an inactive, undefeated arena in PrePhase1, World.Arena reads as an "
           "arena active, undefeated, phase 0");
}

TEST_CASE("the arena after the move must be the same object, reading as it did before") {
  CHECK(cv::CheckArenaAfter(kGuarded, Arena(kNotStarted), Arena(kNotStarted)));
  CHECK_FALSE(cv::CheckArenaAfter(kGuarded, Arena(kNotStarted), Arena(kNotStarted, 0x2000)));
  CHECK_FALSE(cv::CheckArenaAfter(kGuarded, Arena(kNotStarted), std::nullopt));
  const Result<void> started =
      cv::CheckArenaAfter(kGuarded, Arena(kNotStarted),
                          Arena(ArenaReading{.active = true, .defeated = false, .phase = 0}));
  REQUIRE_FALSE(started);
  CHECK_EQ(started.error().message,
           "outside: the arena was an arena inactive, undefeated, phase 0 before the move and is "
           "an arena active, undefeated, phase 0 after it");
}

TEST_CASE("the player arrived within half a metre of the destination") {
  CHECK(cv::Arrived(kCoin, Vector{.x = kCoin.x + 50, .y = kCoin.y, .z = kCoin.z}));
  CHECK_FALSE(cv::Arrived(kCoin, Vector{.x = kCoin.x, .y = kCoin.y, .z = kCoin.z - 51}));
  CHECK_FALSE(cv::Arrived(kCoin, Vector{.x = kNaN, .y = 0, .z = 0}));
}

TEST_CASE("a placement whose hold record can't be read is unavailable, not untouched") {
  CHECK_EQ(cv::GroundPlacementState(std::nullopt, false), PlacementState::kUnavailable);
  CHECK_EQ(cv::GroundPlacementState(std::nullopt, true), PlacementState::kUnavailable);
  CHECK_EQ(cv::GroundPlacementState(false, false), PlacementState::kUntouched);
  CHECK_EQ(cv::GroundPlacementState(true, false), PlacementState::kTaken);
  CHECK_EQ(cv::GroundPlacementState(false, true), PlacementState::kTaken);

  // A chest's hold record and ChestState Opening or Opened (research/chests.md).
  CHECK_EQ(cv::ChestPlacementState(std::nullopt, false, true), PlacementState::kUnavailable);
  CHECK_EQ(cv::ChestPlacementState(false, false, false), PlacementState::kUntouched);
  CHECK_EQ(cv::ChestPlacementState(false, true, false), PlacementState::kOpening);
  CHECK_EQ(cv::ChestPlacementState(false, false, true), PlacementState::kOpened);
  CHECK_EQ(cv::ChestPlacementState(true, false, false), PlacementState::kOpened);
  CHECK_EQ(cv::Describe(PlacementState::kUnavailable), "state unavailable");
}

cv::Placement At(std::string key, Vector location) {
  return {.key = std::move(key),
          .kind = cv::PlacementKind::kGround,
          .location = location,
          .state = PlacementState::kUntouched,
          .distance = 0};
}

TEST_CASE("nearest keeps the placements within the radius, nearest first, up to the limit") {
  const Vector origin{.x = 0, .y = 0, .z = 0};
  const std::vector<cv::Placement> placements = {
      At("far", Vector{.x = 0, .y = 0, .z = 2000}),  At("b", Vector{.x = 300, .y = 0, .z = 0}),
      At("a", Vector{.x = 0, .y = -300, .z = 0}),    At("near", Vector{.x = 10, .y = 0, .z = 0}),
      At("edge", Vector{.x = 0, .y = 1000, .z = 0}), At("nan", Vector{.x = kNaN, .y = 0, .z = 0}),
  };
  const std::vector<cv::Placement> nearest = cv::Nearest(placements, origin, 1000, 3);
  REQUIRE_EQ(nearest.size(), 3);
  CHECK_EQ(nearest[0].key, "near");
  CHECK_EQ(nearest[0].distance, doctest::Approx(10));
  CHECK_EQ(nearest[1].key, "a");  // equal distances in key order
  CHECK_EQ(nearest[2].key, "b");

  const std::vector<cv::Placement> all = cv::Nearest(placements, origin, 1000, 10);
  REQUIRE_EQ(all.size(), 4);
  CHECK_EQ(all.back().key, "edge");
}

TEST_CASE("positioning refuses before its declarations resolve, without touching the game") {
  test::OnGameThread([](ue::GameThread game_thread) {
    CHECK_FALSE(cv::ReadPlayerPosition(game_thread));
    CHECK_FALSE(cv::NearbyPlacements(game_thread, 1000, 10));
    const Result<const ApproachPoint*> coin = cv::FindApproachPoint("coin");
    REQUIRE(coin);
    CHECK_FALSE(cv::Approach(game_thread, **coin));
  });
}

}  // namespace
}  // namespace cvap
