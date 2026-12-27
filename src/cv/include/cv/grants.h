// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_GRANTS_H_
#define SRC_CV_INCLUDE_CV_GRANTS_H_

#include <cstdint>
#include <optional>
#include <string_view>

#include "base/error.h"
#include "ue/game_thread.h"

namespace cvap::cv {

struct GrantResult {
  int64_t added = 0;
  int64_t stored = 0;
  bool already_owned = false;
  Result<void> notice;  // A supplemental notice can fail after an award succeeds.
};

// The supported equipment range for development grants (research/granting.md).
inline constexpr int32_t kMaxGrantLevel = 10;

// Supported upgrade levels from the Regeneration experiments (research/regen.md).
inline constexpr int32_t kMaxActivationLevel = 6;
inline constexpr int32_t kMaxExtensionLevel = 7;

// Succeeds when a grant could run now: a live player in a settled, unfaded Offline field with no
// cutscene, exclusive menu or dialog (research/granting.md, "Timing").
[[nodiscard]] Result<void> GrantReady(ue::GameThread game_thread);

// Grants at a safe point in an Offline field. The game can accept fewer than requested.
[[nodiscard]] Result<GrantResult> Give(ue::GameThread game_thread, std::string_view asset,
                                       int32_t count, std::optional<int32_t> level = std::nullopt);

// Ensures at least the requested factor level, without creating a consumable.
[[nodiscard]] Result<GrantResult> EnsureRegeneration(ue::GameThread game_thread,
                                                     std::string_view asset, int32_t level);

// Requires a safe Offline field. Returns the observed increase in the Haze balance.
[[nodiscard]] Result<int32_t> GiveHaze(ue::GameThread game_thread, int32_t amount);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_GRANTS_H_
