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

// Preview one possessive label. Reject empty or space-only names, line breaks,
// control characters, invalid UTF-8 and names over 256 bytes before submission.
// The two command words use ASCII US for spaces (tools/host.py).
[[nodiscard]] Result<void> PreviewSend(std::string_view item, std::string_view player,
                                       const PreviewRow& submit);

// Alternate stock counts and one-count sends. Only 8 or 12 rows are supported.
[[nodiscard]] Result<void> PreviewBurst(int count, const PreviewRow& submit);

// Submit eight one-count sends to compare narrow, wide, Unicode and long labels.
[[nodiscard]] Result<void> PreviewLengths(const PreviewRow& submit);

}  // namespace cvap::dev
#endif  // SRC_DEV_INCLUDE_DEV_PICKUP_PREVIEW_H_
