// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/generated.h"

#include <array>
#include <cstdint>
#include <string_view>

#include "doctest/doctest.h"

#include "ap/delivery.h"
#include "cv/events.h"

namespace cvap::ap {

namespace {

// data/catalog.json, reviewed in #73: the four preview items, by ID.
struct Article {
  int64_t id;
  std::string_view path;
};
constexpr std::array kArticles{
    Article{.id = 610000,
            .path = "CodeVein/Content/Items/Category/BuildUpBc/DA_Item_BuildUp_EnhanceBc_1"},
    Article{.id = 610001,
            .path = "CodeVein/Content/Characters/Blueprints/Player/Weapons/Hammer/"
                    "DA_WeaponArticle_Hammer_B"},
    Article{.id = 610002,
            .path = "CodeVein/Content/Characters/Blueprints/Player/Weapons/Hammer/"
                    "DA_WeaponArticle_Hammer_A_Col2"},
    Article{
        .id = 610003,
        .path = "CodeVein/Content/Items/Category/NonEssential/DA_Item_Expendables_NonEssential_9"},
};

// The apworld's slot data for the sample YAML (apworld/codevein/__init__.py, data/README.md).
constexpr const char* kSlotData =
    R"({"slot_data_version": 1, "data_version": 1, "goal": "oliver",
        "features": {"extra_pickups": false}})";

cv::PickupEvidence Pickup(const char* actor) {
  return {.actor = actor, .level = "St02_Underpass_GameBP", .gained = true, .held = false};
}

}  // namespace

TEST_CASE("each shared item is its article, once per receipt") {
  for (const auto& [id, path] : kArticles) {
    CAPTURE(id);
    REQUIRE(GeneratedDelivery(id).has_value());
    const Delivery delivery = GeneratedDelivery(id).value_or(Delivery{.asset = {}, .count = 0});
    CHECK_EQ(delivery.asset, path);
    CHECK_EQ(delivery.count, 1);
    CHECK_EQ(delivery.kind, GrantKind::kArticle);
  }
  // The rig's items and an unallocated ID are not the generated room's.
  CHECK_FALSE(GeneratedDelivery(590001).has_value());
  CHECK_FALSE(GeneratedDelivery(610004).has_value());
  CHECK_FALSE(GeneratedDelivery(611000).has_value());
}

TEST_CASE("only the Add4 placement reports its catalog check") {
  // data/catalog.json: Add4 is 611000; UC4 (611001) shares its article but is another check.
  // #7 observed distinct Add4 and UC4 placements in this level (research/checks-rcu.md).
  CHECK_EQ(GeneratedPickup(), 611000);
  CHECK(IsAdd4Pickup(Pickup("BP_FieldTriggerItem_Add4")));
  auto held = Pickup("BP_FieldTriggerItem_Add4");
  held.gained = false;
  held.held = true;
  CHECK(IsAdd4Pickup(held));
  held.held = false;
  CHECK_FALSE(IsAdd4Pickup(held));
  CHECK_FALSE(IsAdd4Pickup(Pickup("FieldTrigger_Item_UC4")));
  auto other_level = Pickup("BP_FieldTriggerItem_Add4");
  other_level.level = "St03_GameBP";
  CHECK_FALSE(IsAdd4Pickup(other_level));
}

TEST_CASE("slot data must follow the preview contract exactly") {
  CHECK(SlotCompatible(kSlotData));
  CHECK(SlotCompatible(
      R"({"slot_data_version": 1, "data_version": 1, "goal": "oliver",
          "features": {"extra_pickups": true}})"));
  for (const char* text : {
           "",
           "not json",
           "[]",
           "{}",
           // The rig's rooms (tools/README.md, "Extended rooms").
           R"({"auto_use_regen_factors": 1})",
           R"({"data_version": 1, "goal": "oliver", "features": {"extra_pickups": false}})",
           R"({"slot_data_version": 2, "data_version": 1, "goal": "oliver",
               "features": {"extra_pickups": false}})",
           R"({"slot_data_version": "1", "data_version": 1, "goal": "oliver",
               "features": {"extra_pickups": false}})",
           R"({"slot_data_version": 1, "data_version": 2, "goal": "oliver",
               "features": {"extra_pickups": false}})",
           R"({"slot_data_version": 1, "data_version": 1, "goal": "other",
               "features": {"extra_pickups": false}})",
           R"({"slot_data_version": 1, "data_version": 1, "features": {"extra_pickups": false}})",
           R"({"slot_data_version": 1, "data_version": 1, "goal": "oliver", "features": {}})",
           R"({"slot_data_version": 1, "data_version": 1, "goal": "oliver",
               "features": {"extra_pickups": 0}})",
           R"({"slot_data_version": 1, "data_version": 1, "goal": "oliver", "features": []})",
       }) {
    CAPTURE(text);
    CHECK_FALSE(SlotCompatible(text));
  }
}

TEST_CASE("rig and generated checks never bind to the other kind of room") {
  constexpr OwnedChecks kNone{};
  constexpr OwnedChecks kRig{.rig = true, .generated = false};
  constexpr OwnedChecks kGenerated{.rig = false, .generated = true};
  // #19's room: seed CodeVeinDelivery, Vein in slot 1 (tools/README.md).
  CHECK(BindingAllowed(true, kNone, false, "CodeVeinDelivery", 1));
  CHECK(BindingAllowed(false, kRig, false, "CodeVeinDelivery", 1));
  CHECK_FALSE(BindingAllowed(false, kRig, false, "CodeVeinDelivery", 2));
  CHECK_FALSE(BindingAllowed(false, kRig, false, "other-room", 1));
  CHECK_FALSE(BindingAllowed(true, kNone, true, "generated", 1));
  CHECK_FALSE(BindingAllowed(false, kRig, true, "generated", 1));
  CHECK_FALSE(BindingAllowed(true, kNone, false, "CodeVeinDelivery", 2));

  CHECK(BindingAllowed(false, kNone, true, "generated", 1));
  CHECK(BindingAllowed(false, kGenerated, true, "generated", 2));
  CHECK_FALSE(BindingAllowed(false, kNone, false, "generated", 1));
  CHECK_FALSE(BindingAllowed(false, kNone, true, "CodeVeinDelivery", 1));
  CHECK_FALSE(BindingAllowed(true, kGenerated, false, "CodeVeinDelivery", 1));

  CHECK(BoundRoomMatches(true, "CodeVeinDelivery", 1));
  CHECK_FALSE(BoundRoomMatches(true, "generated", 1));
  CHECK(BoundRoomMatches(false, "generated", 1));
  CHECK_FALSE(BoundRoomMatches(false, "CodeVeinDelivery", 1));
}

}  // namespace cvap::ap
