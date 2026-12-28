// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Development positioning, the part without the game (the unit tests drive it): the named
// approach points `goto` may move the player to, the checks a destination must pass, and how
// `nearest` classifies and orders the placements around the player (research/engine.md,
// "Positions and approach points"). Development builds only.
#ifndef SRC_CV_INCLUDE_CV_APPROACH_H_
#define SRC_CV_INCLUDE_CV_APPROACH_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"

namespace cvap::cv {

// The engine's FVector (UE 4.18: three floats), as Actor:K2_GetActorLocation returns it.
struct Vector {
  static constexpr std::string_view kName = "Vector";
  float x = 0;
  float y = 0;
  float z = 0;
};

// The engine's FRotator (UE 4.18: pitch, yaw, roll in degrees).
struct Rotator {
  static constexpr std::string_view kName = "Rotator";
  float pitch = 0;
  float yaw = 0;
  float roll = 0;
};

[[nodiscard]] float Distance(Vector a, Vector b);

// Whether a point has been checked in the game: a verified point was reached from a disposable
// Offline save, with its target unchanged and normal input afterwards. Only verified points move
// the player; the others wait for a controlled calibration.
enum class PointStatus : uint8_t { kUnverified, kVerified };

// A named place next to a placed actor (its anchor), as an offset from the anchor's location in
// the loaded world. The live world's coordinates are not the census's (research/engine.md,
// "Positions and approach points"), so a point never holds absolute coordinates.
struct ApproachPoint {
  std::string_view name;
  std::string_view anchor;       // placement key: "<world>.<actor>", as research/checks-rcu.md
  std::optional<Vector> offset;  // none until calibrated
  PointStatus status = PointStatus::kUnverified;
  std::string_view evidence;  // where the offset came from
};

// An offset longer than this is a mistake in the table, not an approach (10 m).
inline constexpr float kMaxApproachOffset = 1000;
// How close the player must end up to the destination for a move to count (0.5 m).
inline constexpr float kArrivalTolerance = 50;

[[nodiscard]] std::span<const ApproachPoint> ApproachPoints();

// The point named `name`, or an error naming the points there are.
[[nodiscard]] Result<const ApproachPoint*> FindApproachPoint(std::string_view name);
[[nodiscard]] Result<const ApproachPoint*> FindApproachPoint(std::span<const ApproachPoint> points,
                                                             std::string_view name);

// Where `point` puts the player, given its anchor's location in the loaded world; refuses a point
// that isn't verified, has no offset, or whose offset is out of bounds.
[[nodiscard]] Result<Vector> ApproachDestination(const ApproachPoint& point, Vector anchor);

// Whether the player at `actual` reached `destination`.
[[nodiscard]] bool Arrived(Vector destination, Vector actual);

// "<world>.<actor>": the placement key of an actor in a loaded world.
[[nodiscard]] std::string PlacementKey(std::string_view world, std::string_view actor);

enum class PlacementKind : uint8_t { kGround, kChest };

// What `nearest` says of a placement. Unavailable means the state couldn't be read (the actor has
// no hold component, or the module's declarations aren't resolved), which says nothing about the
// check. HoldStateComponent:GetBooldata gives false for a record never written, so that reads as
// untouched.
enum class PlacementState : uint8_t { kUntouched, kTaken, kOpening, kOpened, kUnavailable };

[[nodiscard]] std::string_view Describe(PlacementState state);

// A ground item: its hold record (absent if unreadable) and FieldTriggerItemBase.bGetItem.
[[nodiscard]] PlacementState GroundPlacementState(std::optional<bool> hold, bool got_item);

// A chest: its hold record (absent if unreadable) and whether its ChestState is Opening or Opened
// (research/chests.md).
[[nodiscard]] PlacementState ChestPlacementState(std::optional<bool> hold, bool opening,
                                                 bool opened);

struct Placement {
  std::string key;
  PlacementKind kind = PlacementKind::kGround;
  Vector location;
  PlacementState state = PlacementState::kUnavailable;
  float distance = 0;
};

// The placements within `radius` of `origin`, nearest first, at most `limit`, with their
// distance filled in.
[[nodiscard]] std::vector<Placement> Nearest(std::vector<Placement> placements, Vector origin,
                                             float radius, std::size_t limit);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_APPROACH_H_
