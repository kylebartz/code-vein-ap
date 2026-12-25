// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_RESTORATIONS_H_
#define SRC_CV_INCLUDE_CV_RESTORATIONS_H_

#include "base/error.h"
#include "base/memory.h"
#include "ue/game_thread.h"

namespace cvap::cv {

#ifdef CVAP_DEV
[[nodiscard]] memory::Address RestorationLookupImplementation();

// Calls the default component with a null vestige, which returns None without a repair
// (research/restorations.md). Checks that every call returns None and reaches the observer.
[[nodiscard]] Result<void> CallRestorationLookupIdle(ue::GameThread game_thread, int calls);
#endif

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_RESTORATIONS_H_
