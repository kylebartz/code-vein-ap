// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT
#ifndef SRC_CV_INCLUDE_CV_SHOPS_H_
#define SRC_CV_INCLUDE_CV_SHOPS_H_

#include "base/error.h"
#include "base/memory.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// Supplies the build's typed trade data table lookup before the first tick.
void SetTradeItemRowFinder(memory::Address finder);

#ifdef CVAP_DEV
[[nodiscard]] memory::Address ShopPurchaseImplementation();
// Checks the live trade tables and a known row without buying anything.
[[nodiscard]] Result<void> CheckShopData(ue::GameThread game_thread);
// Exercise rejected calls through the installed native hook with no world context.
[[nodiscard]] Result<void> CallShopPurchaseIdle(ue::GameThread game_thread, int calls);
#endif

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_SHOPS_H_
