// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Development positioning in the game: where the player is, the ground items and chests around
// them, and one move to a verified approach point (cv/approach.h). Offline only; it reads the
// placements and never interacts with them, and changes no flag, reward, enemy or save
// (research/engine.md, "Positions and approach points"). Development builds only.
#ifndef SRC_CV_INCLUDE_CV_POSITIONING_H_
#define SRC_CV_INCLUDE_CV_POSITIONING_H_

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "base/error.h"
#include "cv/approach.h"
#include "ue/game_thread.h"

namespace cvap::cv {

struct PlayerPosition {
  std::string character;  // the player character's object name, e.g. BP_Player_C_0
  std::string world;      // the world it is in, e.g. MainGame
  Vector location;
  Rotator rotation;
};

// The player in a settled Offline field.
[[nodiscard]] Result<PlayerPosition> ReadPlayerPosition(ue::GameThread game_thread);

// The ground items and chests within `radius` of the player, nearest first, at most `limit`. One
// walk of the object array, as the listing dev commands do (docs/standards/performance.md).
[[nodiscard]] Result<std::vector<Placement>> NearbyPlacements(ue::GameThread game_thread,
                                                              float radius, std::size_t limit);

struct ApproachResult {
  std::string anchor;  // the anchor's object path
  Vector anchor_location;
  Vector before;
  Vector destination;
  Vector after;
  std::optional<TargetReading> target_before;  // none for an anchor that isn't a placement
  std::optional<TargetReading> target_after;
};

// Moves the player once to `point`, at a safe point in an Offline field (cv::GrantReady), if its
// anchor is loaded, the point is verified and its target reads as CheckTargetBefore wants; then
// reads the player's location and the target again. Fails, with the locations and both readings,
// if the player didn't arrive or the target changed or became unreadable: nothing is retried or
// moved back. A point it refuses before moving gives the anchor's location and the player's
// offset from it in the error, for a calibration.
[[nodiscard]] Result<ApproachResult> Approach(ue::GameThread game_thread,
                                              const ApproachPoint& point);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_POSITIONING_H_
