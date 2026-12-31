// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "underground-data/underground_data.h"

#include <algorithm>

#include "shared-data/shared_data.h"

namespace cvap::underground_data {

// The offline #124 tables sit beside the client's, which stay the preview (data/README.md).
static_assert(shared_data::kDataVersion == 2 && shared_data::kLocations.size() == 5);
static_assert(kSchemaVersion == 2 && kDataVersion == 3);
static_assert(kGoal == "oliver" && kGoalLocation == 611003);

// research/checks-rcu.md's Underground catalog: 34 placements, 27 ground, 6 chests and Oliver.
static_assert(kLocations.size() == 34 && kItems.size() == 25);
static_assert(std::ranges::count(kLocations, LocationKind::kGround, &Location::kind) == 27);
static_assert(std::ranges::count(kLocations, LocationKind::kChest, &Location::kind) == 6);

// Every placement is found by its own game key, and only a catalog key is found.
static_assert(std::ranges::all_of(kLocations, [](const Location& row) {
  return FindLocation(row.game_key) == &row;
}));
static_assert(FindLocation("Boss_St02")->id == 611003 &&
              FindLocation("Boss_St02")->kind == LocationKind::kBoss);
// The journal's UC5 lies on the City Center link map and gives the Den of the Dead map.
static_assert(FindLocation("St02_St05_GameBP.FieldTrigger_Item_UC5")->kind ==
              LocationKind::kGround);
static_assert(
    std::ranges::find(kItems, FindLocation("St02_St05_GameBP.FieldTrigger_Item_UC5")->vanilla_item,
                      &Item::id)
        ->kind == ItemKind::kMap);
static_assert(FindLocation("St02_Underpass_GameBP.FieldTrigger_Item_UC5") == nullptr);
static_assert(FindLocation("") == nullptr && FindLocation("Boss_St03") == nullptr);

}  // namespace cvap::underground_data
