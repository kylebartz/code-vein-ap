// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The one maker of GameThread tokens, private to ue/ (under internal/, which only ue's own sources
// have on their include path): the task queue's work on the game thread, the first-tick function
// the tick hook calls, checked native calls already on the game thread, and the engine waiter's
// read-only search of the object array before the first tick (ARCHITECTURE.md, "Threads").
#ifndef SRC_UE_INTERNAL_UE_GAME_THREAD_ACCESS_H_
#define SRC_UE_INTERNAL_UE_GAME_THREAD_ACCESS_H_

#include "ue/game_thread.h"

namespace cvap::ue {

class GameThreadAccess {
 public:
  static GameThread Token() { return {}; }
};

}  // namespace cvap::ue

#endif  // SRC_UE_INTERNAL_UE_GAME_THREAD_ACCESS_H_
