// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_CHESTS_H_
#define SRC_CV_INCLUDE_CV_CHESTS_H_

#include <optional>
#include <string_view>

#include "base/error.h"
#include "base/memory.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// A chest placement whose award the AP layer replaces, by its actor and level as ChestOpened names
// them. The strings have static storage: the chest's state hook compares against them.
struct ReplacedChest {
  std::string_view level;
  std::string_view actor;
};

// On the game thread: the chest whose award is withheld, or none. Only its next player opening
// (Opening -> Opened) is affected, and in it only the one award its spawned contents make for its
// own contents row; the opening, the spawned actor's completion and the chest's hold stay native
// (research/chests.md, "Award call"). A save load, an unload, a new game and a reload clear it, so
// a stale character's chest is vanilla.
void SetReplacedChest(ue::GameThread game_thread, std::optional<ReplacedChest> chest);

struct ChestFunctions {
  memory::Address set_state = 0;
  memory::Address spawn_contents = 0;
  // The guard on CharacterHelper:GetItemOrWeaponOrJinkaku's implementation, or 0 if not installed.
  memory::Address award = 0;
};

// The installed state hook, the resolved native ItemChestBase spawn override and the award guard.
[[nodiscard]] Result<ChestFunctions> ResolvedChestFunctions(ue::GameThread game_thread);

// Exercises the hook with Wait on the class default object, which already holds Wait.
[[nodiscard]] Result<void> CallChestStateIdle(ue::GameThread game_thread, int calls);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_CHESTS_H_
