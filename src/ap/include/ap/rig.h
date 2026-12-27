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
// The Regen factors and a stack the game limits, which only the extended rooms place
// (tools/README.md, "Extended rooms"); the fixed #19 room places none of them.
inline constexpr int64_t kRigActivation = 590003;
inline constexpr int64_t kRigExtension = 590004;
inline constexpr int64_t kRigLimited = 590005;

// The fixture's stand-in items as articles from the census (research/checks-rcu.md): a stackable
// consumable, and an own-world reward that differs from Add4's vanilla Awake MJ018, so the mod
// gives it rather than the native pickup (tools/README.md, "Drive delivery for #18"); then the
// extended rooms' factors and limited stack (tools/README.md, "Extended rooms").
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
  // Needle of Unity: the census gives it `MaxInventoryNumber` 1 and `bSendableToStorage` false,
  // so three copies ask for more than the game can hold (research/granting.md, "Limited stacks").
  if (item == kRigLimited) {
    return Delivery{
        .asset = "CodeVein/Content/Items/Category/GameSystem/DA_Item_GameSystem_TeleportToHost",
        .count = 3,
        .kind = GrantKind::kArticle};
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
