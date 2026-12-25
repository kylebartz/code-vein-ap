// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_BOSSES_H_
#define SRC_CV_INCLUDE_CV_BOSSES_H_

#include "base/error.h"
#include "base/memory.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// For the declarations suite. Zero if the hook is missing.
[[nodiscard]] memory::Address BossRewardImplementation();

#ifdef CVAP_DEV
// For the bosses suite. Checks the loaded instances and returns their count.
[[nodiscard]] Result<int> CheckBossRewardDispatch(ue::GameThread game_thread);

// For the performance suite. The template has no world or reward recipients.
[[nodiscard]] Result<void> CallBossRewardIdle(ue::GameThread game_thread, int calls);
#endif

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_BOSSES_H_
