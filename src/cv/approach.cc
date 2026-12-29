// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/approach.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/error.h"

namespace cvap::cv {

// The first approach points (#134), each verified in the game on Steam (research/engine.md,
// "Positions and approach points").
static constexpr std::array kPoints = {
    ApproachPoint{.name = "coin",
                  .anchor = "St02_Underpass_GameBP.FieldTrigger_Item_C11_12",
                  .target = PlacementKind::kGround,
                  // #75's route stood the player 87 units above each ground item it took.
                  .offset = Vector{.x = 0, .y = 0, .z = 87},
                  .status = PointStatus::kVerified,
                  .evidence = "#75 route: ground items at +87 z",
                  .arena = {}},
    ApproachPoint{.name = "heavy-axe-chest",
                  .anchor = "St02_Underpass_GameBP.BP_ItemBox2_1139",
                  .target = PlacementKind::kChest,
                  // #69's chest probe stood the player here, beside the closed chest.
                  .offset = Vector{.x = 99, .y = 0, .z = 103},
                  .status = PointStatus::kVerified,
                  .evidence = "#69 chest probe position",
                  .arena = {}},
    // The west approach, on the ramp outside the west wall: the arena actor is ~2,700 units from
    // it, past kMaxApproachOffset, so the wall is the anchor. The z is the standing centre the
    // pawn's floor sweep predicts over the ramp, plus its 2.15 floor gap (research/engine.md,
    // "Positions and approach points").
    ApproachPoint{.name = "oliver-outside",
                  .anchor = "St02_Underpass_Enemy.BossWall_Block01_2",
                  .target = std::nullopt,
                  .offset = Vector{.x = -500, .y = 40, .z = -59.8F},
                  .status = PointStatus::kVerified,
                  .evidence = "#134 floor window: swept floor, reached, arena unchanged at +10 s",
                  // The move must leave Oliver's arena as it was: not yet started.
                  .arena = "St02_Underpass_Enemy.BP_BossArea_St02"},
};

float Distance(Vector a, Vector b) {
  const float dx = a.x - b.x;
  const float dy = a.y - b.y;
  const float dz = a.z - b.z;
  return std::sqrt((dx * dx) + (dy * dy) + (dz * dz));
}

std::span<const ApproachPoint> ApproachPoints() { return kPoints; }

Result<const ApproachPoint*> FindApproachPoint(std::string_view name) {
  return FindApproachPoint(ApproachPoints(), name);
}

Result<const ApproachPoint*> FindApproachPoint(std::span<const ApproachPoint> points,
                                               std::string_view name) {
  const auto found = std::ranges::find(points, name, &ApproachPoint::name);
  if (found != points.end()) return &*found;

  std::string names;
  for (const ApproachPoint& point : points) {
    names += names.empty() ? "" : ", ";
    names += point.name;
  }
  return Fail(std::format("no approach point named {} (there are: {})", name, names));
}

Result<Vector> ApproachDestination(const ApproachPoint& point, Vector anchor) {
  if (!point.offset) return Fail(std::format("{} has no calibrated offset", point.name));
  if (point.status != PointStatus::kVerified) {
    return Fail(std::format("{} is not verified in the game (calibration only)", point.name));
  }
  const Vector offset = *point.offset;
  if (!std::isfinite(offset.x) || !std::isfinite(offset.y) || !std::isfinite(offset.z) ||
      Distance(offset, Vector{}) > kMaxApproachOffset) {
    return Fail(std::format("{}'s offset is out of bounds", point.name));
  }
  if (!std::isfinite(anchor.x) || !std::isfinite(anchor.y) || !std::isfinite(anchor.z)) {
    return Fail(std::format("{}'s anchor has no valid location", point.name));
  }
  return Vector{.x = anchor.x + offset.x, .y = anchor.y + offset.y, .z = anchor.z + offset.z};
}

static std::string_view Describe(PlacementKind kind) {
  return kind == PlacementKind::kChest ? "chest" : "ground item";
}

std::string Describe(const std::optional<TargetReading>& reading) {
  if (!reading) return "not a placement";
  return std::format("{} {}", Describe(reading->kind), Describe(reading->state));
}

Result<void> CheckTargetBefore(const ApproachPoint& point,
                               const std::optional<TargetReading>& before) {
  if (!point.target) {
    if (!before) return {};
    return Fail(std::format("{}: the landmark reads as a {}", point.name, Describe(before)));
  }
  if (!before || before->kind != *point.target) {
    return Fail(std::format("{}: the target should be a {}, it reads as {}", point.name,
                            Describe(*point.target), Describe(before)));
  }
  if (before->state == PlacementState::kUnavailable) {
    return Fail(std::format("{}: the target's state is unavailable", point.name));
  }
  return {};
}

Result<void> CheckTargetAfter(const ApproachPoint& point,
                              const std::optional<TargetReading>& before,
                              const std::optional<TargetReading>& after) {
  const bool same = before.has_value() == after.has_value() &&
                    (!before || (before->kind == after->kind && before->state == after->state));
  if (same) return {};
  return Fail(std::format("{}: the target was {} before the move and is {} after it", point.name,
                          Describe(before), Describe(after)));
}

std::string Describe(const std::optional<ArenaObservation>& arena) {
  if (!arena) return "no arena";
  if (!arena->reading) return "an arena whose state is unavailable";
  const ArenaReading& reading = *arena->reading;
  return std::format("an arena {}, {}, phase {}", reading.active ? "active" : "inactive",
                     reading.defeated ? "defeated" : "undefeated", reading.phase);
}

Result<void> CheckUnique(const ApproachPoint& point, std::string_view key, std::size_t count) {
  if (count == 1) return {};
  if (count == 0) return Fail(std::format("{}: {} is not loaded here", point.name, key));
  return Fail(std::format("{}: {} names {} loaded actors", point.name, key, count));
}

Result<void> CheckArenaBefore(const ApproachPoint& point,
                              const std::optional<ArenaObservation>& before) {
  if (point.arena.empty()) return {};
  if (!before) return Fail(std::format("{}: {} is not loaded here", point.name, point.arena));
  const bool ready = before->reading && !before->reading->active && !before->reading->defeated &&
                     before->reading->phase == kArenaPrePhase1;
  if (ready) return {};
  return Fail(std::format("{}: needs an inactive, undefeated arena in PrePhase1, {} reads as {}",
                          point.name, point.arena, Describe(before)));
}

Result<void> CheckArenaAfter(const ApproachPoint& point,
                             const std::optional<ArenaObservation>& before,
                             const std::optional<ArenaObservation>& after) {
  const auto same_reading = [](const ArenaReading& a, const ArenaReading& b) {
    return a.active == b.active && a.defeated == b.defeated && a.phase == b.phase;
  };
  const bool same =
      before.has_value() == after.has_value() &&
      (!before || (before->object == after->object &&
                   before->reading.has_value() == after->reading.has_value() &&
                   (!before->reading || same_reading(*before->reading, *after->reading))));
  if (same) return {};
  const bool other = before && after && before->object != after->object;
  return Fail(std::format("{}: the arena was {} before the move and is {}{} after it", point.name,
                          Describe(before), other ? "another object, " : "", Describe(after)));
}

bool Arrived(Vector destination, Vector actual) {
  return Distance(destination, actual) <= kArrivalTolerance;
}

std::string PlacementKey(std::string_view world, std::string_view actor) {
  return std::format("{}.{}", world, actor);
}

std::string_view Describe(PlacementState state) {
  switch (state) {
    case PlacementState::kUntouched:
      return "untouched";
    case PlacementState::kTaken:
      return "taken";
    case PlacementState::kOpening:
      return "opening";
    case PlacementState::kOpened:
      return "opened";
    case PlacementState::kUnavailable:
      break;
  }
  return "state unavailable";
}

// The hold record is the saved state (research/checks-rcu.md); without it nothing is claimed,
// whatever the actor's own field says.
PlacementState GroundPlacementState(std::optional<bool> hold, bool got_item) {
  if (!hold) return PlacementState::kUnavailable;
  return *hold || got_item ? PlacementState::kTaken : PlacementState::kUntouched;
}

PlacementState ChestPlacementState(std::optional<bool> hold, bool opening, bool opened) {
  if (!hold) return PlacementState::kUnavailable;
  if (*hold || opened) return PlacementState::kOpened;
  if (opening) return PlacementState::kOpening;
  return PlacementState::kUntouched;
}

std::vector<Placement> Nearest(std::vector<Placement> placements, Vector origin, float radius,
                               std::size_t limit) {
  for (Placement& placement : placements) {
    placement.distance = Distance(origin, placement.location);
  }
  std::erase_if(placements, [radius](const Placement& placement) {
    return !(placement.distance <= radius);  // a NaN distance is never near
  });
  std::ranges::sort(placements, [](const Placement& a, const Placement& b) {
    return std::pair(a.distance, std::string_view(a.key)) <
           std::pair(b.distance, std::string_view(b.key));
  });
  if (placements.size() > limit) placements.resize(limit);
  return placements;
}

}  // namespace cvap::cv
