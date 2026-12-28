// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_CHESTS_H_
#define SRC_CV_INCLUDE_CV_CHESTS_H_

#include <optional>

#include "base/error.h"
#include "base/memory.h"
#include "cv/pickups.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// On the game thread: the rule for the one chest placement the AP layer tracks, by its catalog key
// as ChestOpened names it, or none. It applies at the chest's own input, since its release commits
// the opening (research/chests.md, "Opening and cancellation"): kRefuse makes the release the
// game's cancel and shows the reason; kReplace accepts a release from Wait, and that opening's
// one award its spawned contents make for its own contents row is withheld, while the opening, the
// spawned actor's completion and the chest's hold stay native (research/chests.md, "Award call").
// An accepted opening keeps its rule if the rule changes before it opens. A save load, an unload, a
// new game and a reload clear the rule and any accepted opening, so a stale character's chest is
// vanilla. Without the input hook (cv.cc logs why) the rule changes nothing.
void SetChestRule(ue::GameThread game_thread, std::optional<GroundRule> rule_now);

#ifdef CVAP_DEV
// A development command's rule for the chest, which applies only while the AP layer gives none, so
// never in configured play; cleared as SetChestRule's is.
void SetDevelopmentChestRule(ue::GameThread game_thread, std::optional<GroundRule> rule_now);
#endif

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
// item chest class's default object (in Wait) that a kReplace rule naming it accepts, every name
// compared in place as on the first release after a load; timed as its own hook. Leaves the
// rules, the found names and the hook's state as they were. Fails without the input hook.
[[nodiscard]] Result<void> CallChestInputIdle(ue::GameThread game_thread, int calls);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_CHESTS_H_
