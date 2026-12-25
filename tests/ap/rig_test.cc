// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/rig.h"

#include "doctest/doctest.h"

#include "cv/events.h"

namespace cvap::ap {

TEST_CASE("the rig reports its pickup with gain or hold-only evidence") {
  // #19 assigns Vein's one location to 591001. #7 observed distinct Add4 and UC4
  // placements of the same Awake MJ018 in this level (research/checks-rcu.md).
  cv::PickupEvidence pickup{};
  pickup.actor = "BP_FieldTriggerItem_Add4";
  pickup.level = "St02_Underpass_GameBP";
  CHECK_FALSE(RigLocation(pickup).has_value());
  pickup.gained = true;
  REQUIRE_EQ(RigLocation(pickup).value_or(0), 591001);

  pickup.gained = false;
  pickup.held = true;
  CHECK_EQ(RigLocation(pickup).value_or(0), 591001);

  pickup.actor = "FieldTrigger_Item_UC4";
  CHECK_FALSE(RigLocation(pickup).has_value());
}

TEST_CASE("the rig check stays in the rig even after disabling new pickups") {
  CHECK(RigBindingAllowed(false, false, "other-room", 2));
  CHECK_FALSE(RigBindingAllowed(true, false, "CodeVeinDelivery", 2));
  CHECK_FALSE(RigBindingAllowed(false, true, "CodeVeinDelivery", 2));
  CHECK_FALSE(RigBindingAllowed(false, true, "other-room", 1));
  CHECK(RigBindingAllowed(false, true, "CodeVeinDelivery", 1));
}

}  // namespace cvap::ap
