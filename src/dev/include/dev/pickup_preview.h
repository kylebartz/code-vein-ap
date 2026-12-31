// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_DEV_INCLUDE_DEV_PICKUP_PREVIEW_H_
#define SRC_DEV_INCLUDE_DEV_PICKUP_PREVIEW_H_

#include <functional>
#include <string_view>

#include "base/error.h"

namespace cvap::dev {

// Synchronous, one game-thread command per row. An empty label requests
// a stock Chemical Light notice. Stop on the first uncertain handoff.
using PreviewRow = std::function<Result<void>(std::u16string_view label, int count)>;

// The two command words escape spaces and percent signs (tools/host.py).
[[nodiscard]] Result<void> PreviewSend(std::string_view item, std::string_view player,
                                       const PreviewRow& submit);
[[nodiscard]] Result<void> PreviewBurst(int count, const PreviewRow& submit);
[[nodiscard]] Result<void> PreviewLengths(const PreviewRow& submit);

}  // namespace cvap::dev
#endif  // SRC_DEV_INCLUDE_DEV_PICKUP_PREVIEW_H_
