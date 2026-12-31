// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_CHESTS_H_
#define SRC_CV_INCLUDE_CV_CHESTS_H_

#include <array>
#include <optional>

#include "base/error.h"
#include "base/memory.h"
#include "cv/pickups.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// One stable slot per Underground chest (research/checks-rcu.md, "Underground catalog").
// An empty slot leaves the native opening alone. Only the first slot is used in the preview.
using ChestRules = std::array<std::optional<GroundRule>, 6>;

// On the game thread, publish the full table by level and actor as ChestOpened names them.
// Each rule applies at the chest's own input, since its release commits
// the opening (research/chests.md, "Opening and cancellation"): kRefuse makes the release the
// game's cancel and shows the reason; kReplace accepts a release from Wait, and that opening's
// one award its spawned contents make for its own contents row is withheld, while the opening, the
// spawned actor's completion and the chest's hold stay native (research/chests.md, "Award call").
// An accepted opening keeps its rule if the rule changes before it opens. A save load, an unload, a
// new game and a reload clear the rule and any accepted opening, so a stale character's chest is
// vanilla. Without the input hook (cv.cc logs why) the rule changes nothing.
void SetChestRules(ue::GameThread game_thread, const ChestRules& rules_now);

struct ChestFunctions {
  memory::Address set_state = 0;
  memory::Address spawn_contents = 0;
  // The guard on CharacterHelper:GetItemOrWeaponOrJinkaku's implementation, or 0 if not installed.
  memory::Address award = 0;
  // The hook on the item chest's input override, or 0 if not installed.
  memory::Address input = 0;
};

// The installed state hook, the resolved native ItemChestBase spawn override, the award guard and
// the input hook.
[[nodiscard]] Result<ChestFunctions> ResolvedChestFunctions(ue::GameThread game_thread);

// Exercises the hook with Wait on the class default object, which already holds Wait.
[[nodiscard]] Result<void> CallChestStateIdle(ue::GameThread game_thread, int calls);
// Runs the input hook's observer, without the game's original, `calls` times on a release of the
// item chest class's default object (in Wait) matching the last of six rules, every name
// compared in place as on the first release after a load; timed as its own hook. Leaves the
// rules, the found names and the hook's state as they were. Fails without the input hook.
[[nodiscard]] Result<void> CallChestInputIdle(ue::GameThread game_thread, int calls);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_CHESTS_H_
