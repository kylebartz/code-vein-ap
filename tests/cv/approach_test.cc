// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/approach.h"

#include <array>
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

TEST_CASE("the first points name #134's targets by their placement keys") {
  // The keys of research/checks-rcu.md and the census's boss arena.
  const std::array<std::pair<std::string_view, std::string_view>, 3> expected = {{
      {"coin", "St02_Underpass_GameBP.FieldTrigger_Item_C11_12"},
      {"heavy-axe-chest", "St02_Underpass_GameBP.BP_ItemBox2_1139"},
      {"oliver-outside", "St02_Underpass_Enemy.BP_BossArea_St02"},
  }};
  for (const auto& [name, anchor] : expected) {
    const Result<const ApproachPoint*> point = cv::FindApproachPoint(name);
    REQUIRE(point);
    CHECK_EQ((*point)->anchor, anchor);
  }
  CHECK_EQ(cv::ApproachPoints().size(), expected.size());
}

TEST_CASE("no point moves the player until it is verified in the game") {
  for (const ApproachPoint& point : cv::ApproachPoints()) {
    CAPTURE(point.name);
    CHECK_EQ(point.status, PointStatus::kUnverified);
    const Result<Vector> destination = cv::ApproachDestination(point, kCoin);
    REQUIRE_FALSE(destination);
    const std::string_view reason =
        point.offset ? "is not verified in the game" : "has no calibrated offset";
    CHECK_NE(destination.error().message.find(reason), std::string::npos);
  }
}

TEST_CASE("a verified point is its offset from the anchor's live location") {
  const ApproachPoint point{.name = "test",
                            .anchor = "World.Actor",
                            .offset = Vector{.x = 99, .y = 0, .z = 103},
                            .status = PointStatus::kVerified,
                            .evidence = ""};
  const Result<Vector> destination = cv::ApproachDestination(point, kCoin);
  REQUIRE(destination);
  CHECK_EQ(destination->x, doctest::Approx(-15799.6F));
  CHECK_EQ(destination->y, doctest::Approx(-3923.0F));
  CHECK_EQ(destination->z, doctest::Approx(38407.4F));
}

TEST_CASE("an offset out of bounds or a location that isn't a number is refused") {
  ApproachPoint point{.name = "test",
                      .anchor = "World.Actor",
                      .offset = Vector{.x = 0, .y = 1001, .z = 0},
                      .status = PointStatus::kVerified,
                      .evidence = ""};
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
