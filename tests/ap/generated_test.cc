// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/generated.h"

#include <array>
#include <cstdint>
#include <string>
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

// Slot data from an apworld before the partner option (data/README.md): a legacy room.
constexpr const char* kSlotData =
    R"({"slot_data_version": 1, "data_version": 1, "goal": "oliver",
        "features": {"extra_pickups": false}})";

cv::PickupEvidence Pickup(const char* actor) {
  return {.actor = actor, .level = "St02_Underpass_GameBP", .held = true, .persistent = true};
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

TEST_CASE("each ground placement reports its own catalog check, matched by its actor") {
  // data/catalog.json: Add4 is 611000, UC4 611001 and the locker Coin 611004. Add4 and UC4 give
  // the same Awake MJ018 and UC4 sets no new flag (research/pickups.md), so only the actor
  // tells them apart.
  CHECK_EQ(GroundLocation(Ground::kAdd4), 611000);
  CHECK_EQ(GroundLocation(Ground::kUc4), 611001);
  CHECK_EQ(GroundLocation(Ground::kCoin), 611004);
  CHECK_EQ(GroundPickup(Pickup("BP_FieldTriggerItem_Add4")), Ground::kAdd4);
  CHECK_EQ(GroundPickup(Pickup("FieldTrigger_Item_UC4")), Ground::kUc4);
  CHECK_EQ(GroundPickup(Pickup("FieldTrigger_Item_C11_12")), Ground::kCoin);
  // Only the saved hold write proves a pickup: a gain, or a hold that isn't persisted, doesn't
  // (research/pickups.md, "Award boundary").
  auto gained = Pickup("FieldTrigger_Item_UC4");
  gained.gained = true;
  gained.held = false;
  gained.persistent = false;
  CHECK_FALSE(GroundPickup(gained).has_value());
  auto unsaved = Pickup("FieldTrigger_Item_UC4");
  unsaved.persistent = false;
  CHECK_FALSE(GroundPickup(unsaved).has_value());
  // The Loss Shard (S) on the way to Add4 is no catalog location (#79).
  CHECK_FALSE(GroundPickup(Pickup("FieldTrigger_Item_C12")).has_value());
  // The catalog's chest is no ground placement, and the key is split only at its level.
  CHECK_FALSE(GroundPickup(Pickup("BP_ItemBox2_1139")).has_value());
  auto split = Pickup("Item_UC4");
  split.level = "St02_Underpass_GameBP.FieldTrigger";
  CHECK_FALSE(GroundPickup(split).has_value());
  auto other_level = Pickup("BP_FieldTriggerItem_Add4");
  other_level.level = "St03_GameBP";
  CHECK_FALSE(GroundPickup(other_level).has_value());

  const auto [level, actor] = GroundActorOf(Ground::kCoin);
  CHECK_EQ(level, "St02_Underpass_GameBP");
  CHECK_EQ(actor, "FieldTrigger_Item_C11_12");
}

TEST_CASE("only compatible slot data says whether the Coin is a check") {
  CHECK_EQ(ExtraPickups(kSlotData), false);
  CHECK_EQ(ExtraPickups(R"({"slot_data_version": 1, "data_version": 1, "goal": "oliver",
                            "features": {"extra_pickups": true}})"),
           true);
  for (const char* text : {
           "",
           R"({"auto_use_regen_factors": 1})",
           R"({"slot_data_version": 1, "data_version": 1, "goal": "oliver", "features": {}})",
           R"({"slot_data_version": 2, "data_version": 1, "goal": "oliver",
               "features": {"extra_pickups": true}})",
       }) {
    CAPTURE(text);
    CHECK_FALSE(ExtraPickups(text).has_value());
  }
}

// The partner option's values and its absence in rooms generated before it (data/README.md,
// "Preview slot data contract").
TEST_CASE("the room's partner option reads none, vanilla, or vanilla when a legacy room lacks it") {
  const std::string prefix =
      R"({"slot_data_version": 1, "data_version": 1, "goal": "oliver",
          "features": {"extra_pickups": false})";
  const auto with = [&](const char* partner) { return prefix + partner + "}"; };
  CHECK_EQ(ParsePartner(with(R"(, "partner": "none")")), PartnerSetting::kNone);
  CHECK_EQ(ParsePartner(with(R"(, "partner": "vanilla")")), PartnerSetting::kVanilla);
  CHECK_EQ(ParsePartner(kSlotData), PartnerSetting::kVanilla);
  for (const std::string& text : {
           with(R"(, "partner": "passive")"),
           with(R"(, "partner": "None")"),
           with(R"(, "partner": 0)"),
           with(R"(, "partner": null)"),
           std::string(R"({"slot_data_version": 2, "data_version": 1, "goal": "oliver",
                           "features": {"extra_pickups": false}, "partner": "none"})"),
           std::string(R"({"auto_use_regen_factors": 1})"),
           std::string("not json"),
       }) {
    CAPTURE(text);
    CHECK_FALSE(ParsePartner(text).has_value());
  }
  // The option is optional: a room with it is still compatible.
  CHECK(SlotCompatible(with(R"(, "partner": "none")")));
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
