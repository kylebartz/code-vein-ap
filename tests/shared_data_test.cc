// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "shared-data/shared_data.h"

namespace cvap::shared_data {

// The Underground preview catalog and research/checks-rcu.md identify two pickups of the same
// article.
static_assert(kLocations[0].id == 611000);
static_assert(kLocations[0].game_key == "St02_Underpass_GameBP.BP_FieldTriggerItem_Add4");
static_assert(kLocations[0].kind == LocationKind::kGround);
static_assert(kLocations[0].vanilla_item == 610000);
static_assert(kLocations[0].vanilla_count == 1);

static_assert(kLocations[1].id == 611001);
static_assert(kLocations[1].game_key == "St02_Underpass_GameBP.FieldTrigger_Item_UC4");
static_assert(kLocations[1].kind == LocationKind::kGround);
static_assert(kLocations[1].vanilla_item == 610000);
static_assert(kLocations[1].vanilla_count == 1);

// data/README.md's preview slot data contract: Oliver is the goal and one feature is a setting.
static_assert(kGoal == "oliver");
static_assert(kGoalLocation == 611003);
static_assert(kFeatures.size() == 1 && kFeatures[0] == "extra_pickups");

}  // namespace cvap::shared_data
