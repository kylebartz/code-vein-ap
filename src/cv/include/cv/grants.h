// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_GRANTS_H_
#define SRC_CV_INCLUDE_CV_GRANTS_H_

#include <chrono>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

#include "base/error.h"
#include "base/timing.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// Shared by confirmed notices and the development previews. The stock
// pickup page supplies the count separately (research/native-ui.md).
[[nodiscard]] inline std::string SendLabel(std::string_view item, std::string_view recipient) {
  return std::format("{}'s {}", recipient, item);
}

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

#ifdef CVAP_DEV
// Label eight notices by count to check the stock page order (research/pickup-ui.md, #126).
inline constexpr int32_t kMaxPreviewCount = 8;

// Checks the fixed example label on a private article. Never notifies the HUD.
[[nodiscard]] Result<void> CheckPickupLabel(ue::GameThread thread);

// One Chemical Light notice, with no inventory change. Acceptance does not prove display.
[[nodiscard]] Result<void> PreviewPickup(ue::GameThread thread, int32_t count);
#endif

// Succeeds when a grant could run now: a live player in a settled, unfaded Offline field with no
// cutscene, exclusive menu or dialog (research/granting.md, "Timing").
[[nodiscard]] Result<void> GrantReady(ue::GameThread game_thread);

// Submit one label to the native pickup page without awarding an item. Never retry. The row shows
// the Archipelago texture when its pak is installed and Chemical Light's icon otherwise.
[[nodiscard]] Result<void> ShowPickupLabel(ue::GameThread thread, std::u16string_view label);

// A settled host field with a live player, a HUD indicator and no fade, sequence or menu.
// Also accepts the prologue and Online mode so a warning can explain why grants are unavailable.
// This check never authorizes grants or other Archipelago effects.
[[nodiscard]] Result<void> FieldNoticeReady(ue::GameThread game_thread);

// Native field popup duration used in research/native-ui.md, "Popup message".
inline constexpr std::chrono::seconds kFieldNoticeDuration{3};

// Shows `message` once in the field HUD's native popup for 3 s (research/native-ui.md, "Popup
// message"). One message shows at a time: a later call replaces it. Each call makes its own
// FText, kept for the process, so it is for messages the player causes, not for every tick.
[[nodiscard]] Result<void> ShowFieldNotice(ue::GameThread game_thread, std::u16string_view message);

// Grants at a safe point in an Offline field. The game can accept fewer than requested.
[[nodiscard]] Result<GrantResult> Give(ue::GameThread game_thread, std::string_view asset,
                                       int32_t count, std::optional<int32_t> level = std::nullopt);

// Ensures at least the requested factor level, without creating a consumable.
[[nodiscard]] Result<GrantResult> EnsureRegeneration(ue::GameThread game_thread,
                                                     std::string_view asset, int32_t level);

// Requires a safe Offline field. Returns the observed increase in the Haze balance.
[[nodiscard]] Result<int32_t> GiveHaze(ue::GameThread game_thread, int32_t amount);

// Calls GetItemOrWeaponOrJinkaku with a null article, for which the native body returns at once
// (research/chests.md, "Award call"), so its guard's observer has calls to judge.
[[nodiscard]] Result<void> CallAwardGuardIdle(ue::GameThread game_thread, int calls);
// The award guard's observer time. It runs on every award in the game, so the performance suite
// judges it against the hook budget, not a save guard's (docs/standards/performance.md).
[[nodiscard]] const timing::Timing& AwardGuardTime();

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_GRANTS_H_
