// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The player's death, observed: a hook on AIDataManager::OnPlayerDeath's implementation, which the
// game's death sequence calls once per death of the player character, as the death fade begins,
// and not for an enemy's (research/engine.md, "Detecting the player's death"). Each death is a
// PlayerDied event (cv/events.h). Nothing here changes what the game does.
#ifndef SRC_CV_INCLUDE_CV_DEATH_H_
#define SRC_CV_INCLUDE_CV_DEATH_H_

#include "base/error.h"
#include "base/memory.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// What the death hook has seen since this load of the DLL hooked it at the first tick: where it
// is (0 if it isn't hooked) and how many deaths.
struct DeathsSeen {
  memory::Address implementation = 0;
  int deaths = 0;
};
[[nodiscard]] DeathsSeen SeenDeaths();

// For the performance suite: calls AIDataManager:OnPlayerDeath through ProcessEvent `calls` times
// with no world and no target, which the game's implementation has nothing to act on and the hook
// doesn't record, so the hook's observer is timed without a death. Fails if the module's
// declarations didn't resolve.
[[nodiscard]] Result<void> CallDeathHookIdle(ue::GameThread game_thread, int calls);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_DEATH_H_
