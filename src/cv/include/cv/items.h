// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Items given to a character, observed: a hook on ItemComponent:RPCServer_GainItem's
// implementation, which a ground item's pickup calls through ProcessEvent on the player's item
// component with the article and the count (research/engine.md, "Hooking a member function").
// Each call that gives an article is an ItemGained event (cv/events.h); one with none, as the
// idle calls', is not. Nothing here changes what the game does.
#ifndef SRC_CV_INCLUDE_CV_ITEMS_H_
#define SRC_CV_INCLUDE_CV_ITEMS_H_

#include "base/error.h"
#include "base/memory.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// What the hook has seen since this load of the DLL hooked it at the first tick: where it is (0
// if it isn't hooked) and how many items it saw given.
struct GainsSeen {
  memory::Address implementation = 0;
  int gains = 0;
};
[[nodiscard]] GainsSeen SeenGains();

// For the performance suite: calls RPCServer_GainItem through ProcessEvent `calls` times on the
// player's item component with no article and a count of 0, which the hook doesn't record and the
// game passes on to the client RPC and then the multicast, whose implementation returns at once on
// a null article (research/engine.md, "Hooking a member function"). Fails if the module's
// declarations didn't resolve or there is no player character.
[[nodiscard]] Result<void> CallItemHookIdle(ue::GameThread game_thread, int calls);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_ITEMS_H_
