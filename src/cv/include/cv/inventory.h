// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_INVENTORY_H_
#define SRC_CV_INCLUDE_CV_INVENTORY_H_

#include <cstdint>
#include <string_view>

#include "base/error.h"
#include "ue/game_thread.h"

namespace cvap::cv {

struct InventoryCount {
  int64_t carried = 0;
  int64_t stored = 0;

  [[nodiscard]] int64_t Total() const { return carried + stored; }
};

// Current copies, including equipped items. Acquired abilities count as one. Equipment counts
// include all upgrade levels and transformations. Article flags record acquisition history.
[[nodiscard]] Result<InventoryCount> ReadInventory(ue::GameThread game_thread,
                                                   std::string_view asset);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_INVENTORY_H_
