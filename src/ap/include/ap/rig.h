// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_RIG_H_
#define SRC_AP_INCLUDE_AP_RIG_H_

#include <cstdint>
#include <optional>
#include <string_view>

#include "cv/events.h"

namespace cvap::ap {

// #19 gives Vein one location. Script supplies the other checks over the wire.
inline constexpr std::string_view kRigSeed = "CodeVeinDelivery";
inline constexpr int kRigSlot = 1;
inline constexpr int64_t kRigPickup = 591001;

// Keep logged rig checks in Vein even after the player disables reporting new ones.
[[nodiscard]] inline bool RigBindingAllowed(bool rig_enabled, bool rig_check_logged,
                                            std::string_view seed, int slot) {
  return (!rig_enabled && !rig_check_logged) || (seed == kRigSeed && slot == kRigSlot);
}

[[nodiscard]] inline std::optional<int64_t> RigLocation(const cv::PickupEvidence& pickup) {
  // The location identity was observed in the game (research/checks-rcu.md).
  if (pickup.level == "St02_Underpass_GameBP" && pickup.actor == "BP_FieldTriggerItem_Add4" &&
      (pickup.gained || pickup.held)) {
    return kRigPickup;
  }
  return std::nullopt;
}

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_RIG_H_
