// The one maker of GameThread tokens, private to ue/ (not under include/): the task queue's work
// on the game thread, and the engine waiter's read-only search of the object array before the
// first tick (ARCHITECTURE.md, "Threads").
#pragma once

#include "ue/game_thread.hpp"

namespace cvap::ue {

class GameThreadAccess {
 public:
  static GameThread token() { return {}; }
};

}  // namespace cvap::ue
