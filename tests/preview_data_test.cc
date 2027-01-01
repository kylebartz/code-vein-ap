// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "preview-data/preview_data.h"

namespace cvap::preview_data {

// The five-check preview fixture and research/checks-rcu.md identify two pickups of the same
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

// data/README.md's preview slot data contract: Oliver is the goal and two features are settings.
static_assert(kSchemaVersion == 2 && kDataVersion == 2);
static_assert(kGoal == "oliver");
static_assert(kGoalLocation == 611003);
static_assert(kFeatures.size() == 2 && kFeatures[0] == "extra_pickups" &&
              kFeatures[1] == "oliver_seal");

// Oliver's Seal is mod state, with no article (docs/scope.md, "What is randomized").
static_assert(kItems[4].id == 610004 && kItems[4].kind == ItemKind::kSeal);
static_assert(kItems[4].article.empty() && kItems[4].unique);

}  // namespace cvap::preview_data
