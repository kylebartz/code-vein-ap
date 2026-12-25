// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_CHECKPOINTS_H_
#define SRC_CV_INCLUDE_CV_CHECKPOINTS_H_

#include <cstdint>

#include "base/error.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// Requests the game's checkpoint spawn in an offline field.
[[nodiscard]] Result<void> Teleport(ue::GameThread game_thread, int32_t field, int32_t point);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_CHECKPOINTS_H_
