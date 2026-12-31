// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// A placement the room has collected elsewhere, still in the world: its trigger is set to the
// game's own Hidden state (FieldTriggerBase:SetState), so it offers no prompt, and put back to
// Active (ActivateAndUpdateOverlaps) when the placement stops being listed. One mechanism for a
// ground item and an item chest: both own one shape, their BindingArea, which SetState switches
// between OverlapAllDynamic and NoCollision; two live windows closed the Coin's and a closed
// chest's open prompt this way and restored it (research/pickups.md, "Trigger state"). The mesh,
// the hold, bGetItem, bHidden and ChestState are never written.
#ifndef SRC_CV_INCLUDE_CV_COLLECTED_TRIGGERS_H_
#define SRC_CV_INCLUDE_CV_COLLECTED_TRIGGERS_H_

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "base/error.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// A placement by its catalog key, `level` and `actor` as LocationTaken names them; the level's
// package ends in /`level`. The strings have static storage.
struct CollectedPlacement {
  std::string_view level;
  std::string_view actor;
};
// The Underground catalog's ground items (research/checks-rcu.md, "Underground catalog").
inline constexpr std::size_t kMaxCollectedPlacements = 27;

enum class CollectedTriggers : uint8_t {
  kSettled,  // as asked, or left as the game has it (absent, taken, opened, changed by another)
  kRetry,    // a listed placement's level isn't loaded yet, or its trigger is in use: try again
};

// On the game thread: hides the trigger of each `collected` placement (at most
// kMaxCollectedPlacements) and shows again each one this module hid that isn't listed now.
//
// A trigger is hidden only if it is the placement's ground item or item chest in its loaded level
// (one bounded walk of the actors of each level the placements name, ue::FindLevelActor), not
// taken, opened or in use (cv/modules.h, TriggerUse), Active, and its BindingArea's profile
// OverlapAllDynamic; the state and the profile are read back after, and a mismatch is put back at
// once and fails. A trigger is shown again only if this module hid it, its slot still holds it,
// it still reads Hidden with NoCollision, and it is still unused; otherwise its record is dropped
// and the trigger left as it is. A trigger left as it is is no failure; one that doesn't read back
// as shown keeps its record, for this load or a later one to try again, and so does one still in
// its slot but loading or being destroyed, which is never read and asks for a retry. Past a failure
// the rest, shows and hides, are still handled, and the first is returned; a failure carries no
// kRetry, so the caller tries again on its own. Nothing is listed for a stale character or
// outside a room: the AP layer passes none.
[[nodiscard]] Result<CollectedTriggers> SetCollectedTriggers(
    ue::GameThread game_thread, std::span<const CollectedPlacement> collected);

// Whether this module holds a trigger hidden, by its record in the host's state: also one an
// earlier load of the DLL hid, which is checked against the game before it is shown again.
[[nodiscard]] bool CollectedTriggersHeld();

// On the game thread, before the mod unloads: shows again every trigger this module hid, as
// SetCollectedTriggers does for an unlisted one; a busy one stays recorded for the next load. Logs
// a failure, as nothing after it can.
void ReleaseCollectedTriggers(ue::GameThread game_thread);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_COLLECTED_TRIGGERS_H_
