// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "shared-data/shared_data.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "preview-data/preview_data.h"

namespace cvap::shared_data {

// The client's tables are the 34-check catalog; the five-check fixture sits beside them with the
// same IDs (data/README.md).
static_assert(preview_data::kDataVersion == 2 && preview_data::kLocations.size() == 5);
static_assert(std::ranges::all_of(preview_data::kLocations, [](const preview_data::Location& row) {
  const auto same = std::ranges::find(kLocations, row.id, &Location::id);
  return same != kLocations.end() && FindLocation(row.game_key) == &*same;
}));
static_assert(kSchemaVersion == 2 && kDataVersion == 3);
static_assert(kGoal == "oliver" && kGoalLocation == 611003);

// research/checks-rcu.md's Underground catalog: 34 placements, 27 ground, 6 chests and Oliver.
static_assert(kLocations.size() == 34 && kItems.size() == 25);
static_assert(std::ranges::count(kLocations, LocationKind::kGround, &Location::kind) == 27);
static_assert(std::ranges::count(kLocations, LocationKind::kChest, &Location::kind) == 6);

// Each placement's game key and check ID, as data/catalog.json and data/underground.json give
// them: the lookup finds every one, and the index orders exactly these rows by key.
struct Expected {
  std::string_view game_key;
  std::int32_t id;
};
constexpr std::array kExpected{
    Expected{.game_key = "St02_Underpass_GameBP.BP_FieldTriggerItem_Add4", .id = 611000},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_UC4", .id = 611001},
    Expected{.game_key = "St02_Underpass_GameBP.BP_ItemBox2_1139", .id = 611002},
    Expected{.game_key = "Boss_St02", .id = 611003},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_C11_12", .id = 611004},
    Expected{.game_key = "St02_Underpass_GameBP.BP_FieldTriggerItem_Add1", .id = 611005},
    Expected{.game_key = "St02_Underpass_GameBP.BP_FieldTriggerItem_Add2", .id = 611006},
    Expected{.game_key = "St02_Underpass_GameBP.BP_FieldTriggerItem_Add3", .id = 611007},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_C", .id = 611008},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_C10", .id = 611009},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_C12", .id = 611010},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_C13", .id = 611011},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_C14", .id = 611012},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_C15", .id = 611013},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_C16", .id = 611014},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_C2", .id = 611015},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_C3", .id = 611016},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_C4", .id = 611017},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_C5", .id = 611018},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_C6", .id = 611019},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_C7", .id = 611020},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_C8", .id = 611021},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_C9", .id = 611022},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_R3", .id = 611023},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_UC2", .id = 611024},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_UC3", .id = 611025},
    Expected{.game_key = "St02_St05_GameBP.FieldTrigger_Item_UC5", .id = 611026},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_UC6", .id = 611027},
    Expected{.game_key = "St02_Underpass_GameBP.FieldTrigger_Item_UC7", .id = 611028},
    Expected{.game_key = "St02_Underpass_GameBP.BP_ItemBox3_1607", .id = 611029},
    Expected{.game_key = "St02_Underpass_GameBP.BP_ItemBox4_2171", .id = 611030},
    Expected{.game_key = "St02_Underpass_GameBP.BP_ItemBox6_3891", .id = 611031},
    Expected{.game_key = "St02_Underpass_GameBP.BP_ItemBox7_4718", .id = 611032},
    Expected{.game_key = "St02_Underpass_GameBP.BP_ItemBox_638", .id = 611033},
};
static_assert(kExpected.size() == kLocationsByGameKey.size());
static_assert(std::ranges::all_of(kExpected, [](const Expected& row) {
  const auto expected = std::ranges::find(kLocations, row.id, &Location::id);
  return expected != kLocations.end() && expected->game_key == row.game_key &&
         FindLocation(row.game_key) == &*expected;
}));
static_assert([] {
  auto keys = kExpected;
  std::ranges::sort(keys, {}, &Expected::game_key);
  return std::ranges::equal(keys, kLocationsByGameKey, {}, &Expected::id,
                            [](std::size_t index) { return kLocations.at(index).id; });
}());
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

}  // namespace cvap::shared_data
