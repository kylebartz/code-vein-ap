// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_GRANTS_H_
#define SRC_CV_INCLUDE_CV_GRANTS_H_

#include <cstdint>
#include <string_view>

#include "base/error.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// Loads a census article package and grants it to the current player in an offline field.
[[nodiscard]] Result<void> Give(ue::GameThread game_thread, std::string_view asset, int32_t count);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_GRANTS_H_
