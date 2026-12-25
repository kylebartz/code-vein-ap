// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_CHESTS_H_
#define SRC_CV_INCLUDE_CV_CHESTS_H_

#include "base/error.h"
#include "base/memory.h"
#include "ue/game_thread.h"

namespace cvap::cv {

struct ChestFunctions {
  memory::Address set_state = 0;
  memory::Address spawn_contents = 0;
};

// The installed state hook and the resolved native ItemChestBase spawn override.
[[nodiscard]] Result<ChestFunctions> ResolvedChestFunctions(ue::GameThread game_thread);

// Exercises the hook with Wait on the class default object, which already holds Wait.
[[nodiscard]] Result<void> CallChestStateIdle(ue::GameThread game_thread, int calls);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_CHESTS_H_
