// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_RIG_H_
#define SRC_AP_INCLUDE_AP_RIG_H_

#include <cstdint>
#include <optional>
#include <string_view>

#include "ap/delivery.h"
#include "cv/events.h"

namespace cvap::ap {

// #19 gives Vein one location. Script supplies the other checks over the wire.
inline constexpr std::string_view kRigSeed = "CodeVeinDelivery";
inline constexpr int kRigSlot = 1;
inline constexpr int64_t kRigPickup = 591001;
inline constexpr int64_t kRigConsumable = 590001;
inline constexpr int64_t kRigOwnReward = 590002;
// Reserved for the Regen factors. The fixed fixture places neither yet.
inline constexpr int64_t kRigActivation = 590003;
inline constexpr int64_t kRigExtension = 590004;

// The fixture's stand-in items (tools/README.md, "Drive delivery for #18"), as articles from the
// census (research/checks-rcu.md): a stackable consumable, and an own-world reward that differs
// from Add4's vanilla Awake MJ018, so the mod gives it rather than the native pickup.
[[nodiscard]] inline std::optional<Delivery> RigDelivery(int64_t item) {
  if (item == kRigConsumable) {
    return Delivery{
        .asset = "CodeVein/Content/Items/Category/Recovery/DA_Item_Expendables_Recovery_1",
        .count = 1,
        .kind = GrantKind::kArticle};
  }
  if (item == kRigOwnReward) {
    return Delivery{
        .asset = "CodeVein/Content/Items/Category/BuildUpWeapon/DA_Item_BuildUp_EnhanceWeapon_1",
        .count = 1,
        .kind = GrantKind::kArticle};
  }
  // The two factor articles from the census (research/regen.md).
  if (item == kRigActivation) {
    return Delivery{
        .asset = "CodeVein/Content/Items/Category/BuildUpPlayer/DA_Item_BuildUp_EnhancePlayer_2",
        .count = 1,
        .kind = GrantKind::kActivation};
  }
  if (item == kRigExtension) {
    return Delivery{
        .asset = "CodeVein/Content/Items/Category/BuildUpPlayer/DA_Item_BuildUp_EnhancePlayer_1",
        .count = 1,
        .kind = GrantKind::kExtension};
  }
  return std::nullopt;
}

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
