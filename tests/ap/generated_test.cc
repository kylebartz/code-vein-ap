// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/generated.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include "doctest/doctest.h"
#include "gml/archipelago/client.h"
#include "gml/archipelago/item_list_cache.h"
#include "gml/archipelago/items.h"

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

// Slot data without the optional partner option (data/README.md): a room that keeps the game's.
constexpr const char* kSlotData =
    R"({"slot_data_version": 1, "data_version": 3, "goal": "oliver",
        "features": {"extra_pickups": false, "oliver_seal": false}})";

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
  CHECK_FALSE(GeneratedDelivery(610025).has_value());
  CHECK_FALSE(GeneratedDelivery(611000).has_value());
}

// --- Oliver's Seal, mod state the save's receipts carry (data/README.md, docs/scope.md).

namespace {

namespace archipelago = gml::archipelago;
namespace fs = std::filesystem;

constexpr int64_t kSeal = 610004;  // data/catalog.json
constexpr int64_t kAwake = 610000;
constexpr int kSlot = 1;
constexpr std::string_view kSeed = "120";

archipelago::Item Receipt(int64_t index, int64_t item, int64_t location, int player = 2) {
  return {.index = index, .item = item, .location = location, .player = player, .flags = 1};
}

archipelago::SaveBinding Bound() {
  auto binding = archipelago::SaveBinding::Create();
  binding.seed = std::string(kSeed);
  binding.slot = kSlot;
  binding.slot_name = "Vein";
  return binding;
}

// Reports every offered item as delivery would: the Seal applied with no game effect.
void ApplyAll(archipelago::ItemTracker& tracker) {
  for (auto batch = tracker.Take(8); !batch.items.empty(); batch = tracker.Take(8)) {
    for (const auto& item : batch.items) {
      CAPTURE(item.item);
      REQUIRE(GeneratedDelivery(item.item).has_value());
      const bool found = batch.mode == archipelago::ItemBatch::Mode::kFound;
      REQUIRE((found ? tracker.MarkFound(item.location) : tracker.MarkApplied(item.index)));
    }
  }
}

// What the mod reads after the save is stored and loaded again offline by a new client, with the
// library's item list cache holding `cached`: the binding as the save wrote it, through the
// library's own encoding (SPEC.md, "Saves").
bool SealAfterReload(const archipelago::SaveBinding& saved,
                     const std::vector<archipelago::Item>& cached) {
  const fs::path dir = fs::temp_directory_path() / "cvap-generated-test-seal";
  fs::remove_all(dir);
  fs::create_directories(dir);
  {
    std::ofstream file(dir / archipelago::ItemListCache::FileName(kSeed, kSlot));
    file << archipelago::ItemListCache::FormatHeader(kSeed, kSlot);
    for (const auto& item : cached) file << archipelago::ItemListCache::FormatEntry(item);
  }
  const auto decoded = archipelago::SaveBinding::Decode(saved.Encode());
  REQUIRE(decoded.has_value());
  bool held = false;
  {
    archipelago::Config config;
    config.game = "Code Vein";
    config.check_log_dir = dir;
    archipelago::Client client(config);
    client.LoadSave(decoded.value_or(archipelago::SaveBinding{}));
    held = OliverSealReceived(client.Binding(), client.ReceivedItems());
  }
  fs::remove_all(dir);
  return held;
}

}  // namespace

TEST_CASE("a received Seal is applied with no game effect and stays with the save's receipts") {
  const auto delivery = GeneratedDelivery(kSeal);
  REQUIRE(delivery.has_value());
  CHECK_EQ(delivery.value_or(Delivery{}).kind, GrantKind::kSeal);
  CHECK(delivery.value_or(Delivery{.asset = "x"}).asset.empty());

  const std::vector items{Receipt(0, kAwake, 611000), Receipt(1, kSeal, 611001)};
  archipelago::ItemTracker tracker;
  tracker.Load(Bound());
  CHECK_FALSE(OliverSealReceived(tracker.Binding(), items));
  tracker.OnConnected();
  REQUIRE_EQ(tracker.OnReceived(0, items), archipelago::ItemLedger::Result::kApplied);
  ApplyAll(tracker);
  CHECK(OliverSealReceived(tracker.Binding(), items));
  CHECK(SealAfterReload(tracker.Binding(), items));

  // An older save, written before the Seal's receipt, does not have it; nor does a held one.
  auto older = tracker.Binding();
  older.applied_count = 1;
  older.fingerprint = archipelago::Fingerprint(std::span(items).first(1));
  CHECK_FALSE(SealAfterReload(older, items));
  auto held = tracker.Binding();
  held.held.push_back({.index = 1, .kind = archipelago::HoldKind::kTemporary, .reason = "x"});
  CHECK_FALSE(SealAfterReload(held, items));
  // Another seed's cache is no evidence: the client's list is empty when it doesn't match.
  CHECK_FALSE(SealAfterReload(tracker.Binding(), {Receipt(0, kSeal, 611000)}));
}

TEST_CASE("a Seal found in this world counts before and after its server entry arrives") {
  archipelago::ItemTracker tracker;
  tracker.Load(Bound());
  tracker.UseCachedList({});  // offline, as at a pickup before the server knows of it
  REQUIRE(tracker.Found(611000, kSeal, kSlot, 1));
  ApplyAll(tracker);
  REQUIRE_EQ(tracker.Binding().applied_count, 0);
  CHECK(OliverSealReceived(tracker.Binding(), {}));
  CHECK(SealAfterReload(tracker.Binding(), {}));

  // The server's entry for that pickup is absorbed: N moves on and the receipt carries it.
  const std::vector items{Receipt(0, kSeal, 611000, kSlot)};
  tracker.OnConnected();
  REQUIRE_EQ(tracker.OnReceived(0, items), archipelago::ItemLedger::Result::kApplied);
  ApplyAll(tracker);
  CHECK_EQ(tracker.Binding().applied_count, 1);
  CHECK(tracker.Binding().pickups.empty());
  CHECK(OliverSealReceived(tracker.Binding(), items));
  CHECK(SealAfterReload(tracker.Binding(), items));
}

TEST_CASE("only compatible slot data says whether Oliver needs his Seal") {
  CHECK_EQ(OliverSeal(kSlotData), false);
  CHECK_EQ(OliverSeal(R"({"slot_data_version": 1, "data_version": 3, "goal": "oliver",
                          "features": {"extra_pickups": false, "oliver_seal": true}})"),
           true);
  for (const char* text : {
           R"({"slot_data_version": 1, "data_version": 3, "goal": "oliver",
               "features": {"extra_pickups": false}})",
           R"({"slot_data_version": 1, "data_version": 2, "goal": "oliver",
               "features": {"extra_pickups": false, "oliver_seal": true}})",
       }) {
    CAPTURE(text);
    CHECK_FALSE(OliverSeal(text).has_value());
  }
}

TEST_CASE("a placement set holds the 34th placement apart from the version 2 byte") {
  // data/underground.json: 34 placements, so the last needs bit 33. The preview's five keep the
  // low bits older builds saved, and only those reach the host's one byte.
  constexpr uint64_t kLast = uint64_t{1} << 33U;
  CHECK_EQ(Bit(ReportedPlacements().back()), kLast);
  CHECK_EQ(Bit(Ground::kAdd4), 0x01U);
  CHECK_EQ(Bit(Ground::kUc4), 0x02U);
  CHECK_EQ(Bit(Ground::kCoin), 0x04U);
  CHECK_EQ(Bit(Ground::kFirstChest), 0x08U);
  CHECK_EQ(Bit(Ground::kOliver), 0x10U);
  CHECK_EQ(Legacy(kLast | Bit(Ground::kUc4)), 0x02U);
  CHECK_EQ(Legacy(GroundSet{0xFFU}), 0x1FU);
  CHECK_EQ(Legacy(GroundSet{0x02U} & ~kLast), 0x02U);
  CHECK_EQ(Legacy(GroundSet{0x02U} & ~Bit(Ground::kUc4)), 0x00U);
}

TEST_CASE("pending checks survive switching between the preview and the Underground catalog") {
  // Five preview bits, then 29 more placements (data/README.md, expanded C++ tables).
  constexpr GroundSet kAll = (GroundSet{1} << 34U) - 1;
  constexpr GroundSet kLast = GroundSet{1} << 33U;
  constexpr GroundSet kSixth = GroundSet{1} << 5U;
  LegacyPickups preview = 0x02;
  GroundSet extra = 0;
  const PendingPickups expanded(preview, extra, kAll);
  expanded.Add(kLast | kSixth);
  CHECK_EQ(preview, 0x02U);
  CHECK_EQ(extra, kLast | kSixth);

  // An older DLL clears UC4 and records the locker Coin while both new checks wait.
  const PendingPickups older(preview);
  CHECK_EQ(older.Read(), 0x02U);
  older.Store(0x04U);
  const PendingPickups resumed(preview, extra, kAll);
  CHECK_EQ(resumed.Read(), kLast | kSixth | 0x04U);
  resumed.Remove(kLast);
  CHECK_EQ(extra, kSixth);
  CHECK_EQ(older.Read(), 0x04U);

  // Even an unexpected low bit in the extra block cannot revive UC4. An older
  // catalog knows nothing about later placements and leaves them alone on clear.
  extra |= 0x02U;
  const PendingPickups partial(preview, extra, kLast);
  CHECK_EQ(partial.Read(), 0x04U);
  partial.Store(0);
  CHECK_EQ(resumed.Read(), kSixth);
  CHECK_EQ(older.Read(), 0U);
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
  // An actor the census has no Underground placement for is no catalog location.
  CHECK_FALSE(GroundPickup(Pickup("FieldTrigger_Item_C1")).has_value());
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

TEST_CASE("every Underground placement reports its own check, by its level and actor") {
  // research/checks-rcu.md, "Ground items and chests", and the IDs data/underground.json gives
  // them. UC5 is on the City Center link map's level.
  struct Expected {
    std::string_view level;
    std::string_view actor;
    int64_t id;
    bool chest;
  };
  constexpr std::string_view kRcu = "St02_Underpass_GameBP";
  constexpr std::array kExpected{
      Expected{.level = kRcu, .actor = "BP_FieldTriggerItem_Add4", .id = 611000, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_UC4", .id = 611001, .chest = false},
      Expected{.level = kRcu, .actor = "BP_ItemBox2_1139", .id = 611002, .chest = true},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_C11_12", .id = 611004, .chest = false},
      Expected{.level = kRcu, .actor = "BP_FieldTriggerItem_Add1", .id = 611005, .chest = false},
      Expected{.level = kRcu, .actor = "BP_FieldTriggerItem_Add2", .id = 611006, .chest = false},
      Expected{.level = kRcu, .actor = "BP_FieldTriggerItem_Add3", .id = 611007, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_C", .id = 611008, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_C10", .id = 611009, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_C12", .id = 611010, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_C13", .id = 611011, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_C14", .id = 611012, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_C15", .id = 611013, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_C16", .id = 611014, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_C2", .id = 611015, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_C3", .id = 611016, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_C4", .id = 611017, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_C5", .id = 611018, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_C6", .id = 611019, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_C7", .id = 611020, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_C8", .id = 611021, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_C9", .id = 611022, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_R3", .id = 611023, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_UC2", .id = 611024, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_UC3", .id = 611025, .chest = false},
      Expected{.level = "St02_St05_GameBP",
               .actor = "FieldTrigger_Item_UC5",
               .id = 611026,
               .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_UC6", .id = 611027, .chest = false},
      Expected{.level = kRcu, .actor = "FieldTrigger_Item_UC7", .id = 611028, .chest = false},
      Expected{.level = kRcu, .actor = "BP_ItemBox3_1607", .id = 611029, .chest = true},
      Expected{.level = kRcu, .actor = "BP_ItemBox4_2171", .id = 611030, .chest = true},
      Expected{.level = kRcu, .actor = "BP_ItemBox6_3891", .id = 611031, .chest = true},
      Expected{.level = kRcu, .actor = "BP_ItemBox7_4718", .id = 611032, .chest = true},
      Expected{.level = kRcu, .actor = "BP_ItemBox_638", .id = 611033, .chest = true},
  };
  GroundSet bits = 0;
  for (const auto& [level, actor, id, chest] : kExpected) {
    CAPTURE(actor);
    const cv::PickupEvidence pickup{
        .actor = std::string(actor), .level = std::string(level), .held = true, .persistent = true};
    cv::ChestOpened opened;
    opened.actor = actor;
    opened.level = level;
    opened.hold_value = true;
    opened.award_withheld = true;
    const auto placement = chest ? OpenedChest(opened) : GroundPickup(pickup);
    REQUIRE(placement.has_value());
    const Ground found = placement.value_or(Ground::kOliver);
    // A ground item's evidence never matches a chest, nor a chest's a ground item.
    CHECK_FALSE((chest ? GroundPickup(pickup) : OpenedChest(opened)).has_value());
    CHECK_EQ(GroundLocation(found), id);
    CHECK_EQ(GroundActorOf(found).level, level);
    CHECK_EQ(GroundActorOf(found).actor, actor);
    CHECK_EQ(bits & Bit(found), 0U);
    bits |= Bit(found);
  }
  CHECK_EQ(BossOf("Boss_St02"), Ground::kOliver);
  bits |= Bit(Ground::kOliver);
  // Every placement once, in catalog order, and the five preview ones on their old bits.
  CHECK_EQ(bits, (GroundSet{1} << 34U) - 1);
  CHECK_EQ(ReportedPlacements().size(), 34U);
  CHECK_EQ(GroundPlacements().size(), 27U);
  CHECK_EQ(ChestPlacements().size(), 6U);
  CHECK_EQ(GroundLocation(ChestPlacements().front()), 611002);
  // UC5's actor on the Underground's own level is no placement.
  CHECK_FALSE(GroundPickup({.actor = "FieldTrigger_Item_UC5",
                            .level = std::string(kRcu),
                            .held = true,
                            .persistent = true})
                  .has_value());
}

TEST_CASE("each Underground receipt is its article, bundles whole in one receipt") {
  // data/underground.json and research/checks-rcu.md's counts: one receipt gives the whole bundle.
  struct Expected {
    int64_t id;
    std::string_view article;
    int32_t count;
  };
  for (const auto& [id, article, count] : {
           Expected{.id = 610005, .article = "DA_Item_Expendables_Recovery_1", .count = 5},
           Expected{.id = 610010, .article = "DA_Item_Expendables_Support_14", .count = 5},
           Expected{.id = 610013, .article = "DA_Item_GameSystem_Milestone_1", .count = 10},
           Expected{.id = 610015, .article = "DA_Item_Expendables_Support_15", .count = 3},
           Expected{.id = 610016, .article = "DA_Item_BuildUp_EnhancePlayer_1", .count = 1},
           Expected{.id = 610019, .article = "DA_DungeonKey_1", .count = 1},
           Expected{.id = 610020, .article = "DA_JinkakuArticle_LongCoat8", .count = 1},
           Expected{.id = 610021, .article = "DA_JinkakuArticle_Drape2", .count = 1},
           Expected{.id = 610024, .article = "DA_WeaponArticle_LargeSword_A", .count = 1},
       }) {
    CAPTURE(id);
    const auto delivery = GeneratedDelivery(id);
    REQUIRE(delivery.has_value());
    CHECK(delivery.value_or(Delivery{}).asset.ends_with(article));
    CHECK_EQ(delivery.value_or(Delivery{}).count, count);
    CHECK_EQ(delivery.value_or(Delivery{}).kind, GrantKind::kArticle);
  }
}

TEST_CASE("only compatible slot data says whether the Coin is a check") {
  CHECK_EQ(ExtraPickups(kSlotData), false);
  CHECK_EQ(ExtraPickups(R"({"slot_data_version": 1, "data_version": 3, "goal": "oliver",
                            "features": {"extra_pickups": true, "oliver_seal": false}})"),
           true);
  for (const char* text : {
           "",
           R"({"auto_use_regen_factors": 1})",
           R"({"slot_data_version": 1, "data_version": 3, "goal": "oliver", "features": {}})",
           R"({"slot_data_version": 2, "data_version": 3, "goal": "oliver",
               "features": {"extra_pickups": true, "oliver_seal": false}})",
       }) {
    CAPTURE(text);
    CHECK_FALSE(ExtraPickups(text).has_value());
  }
}

// The partner option's values and its absence in rooms generated before it (data/README.md,
// "Preview slot data contract").
TEST_CASE("the room's partner option reads none, vanilla, or vanilla when a legacy room lacks it") {
  const std::string prefix =
      R"({"slot_data_version": 1, "data_version": 3, "goal": "oliver",
          "features": {"extra_pickups": false, "oliver_seal": false})";
  const auto with = [&](const char* partner) { return prefix + partner + "}"; };
  CHECK_EQ(ParsePartner(with(R"(, "partner": "none")")), PartnerSetting::kNone);
  CHECK_EQ(ParsePartner(with(R"(, "partner": "vanilla")")), PartnerSetting::kVanilla);
  CHECK_EQ(ParsePartner(kSlotData), PartnerSetting::kVanilla);
  for (const std::string& text : {
           with(R"(, "partner": "passive")"),
           with(R"(, "partner": "None")"),
           with(R"(, "partner": 0)"),
           with(R"(, "partner": null)"),
           std::string(R"({"slot_data_version": 2, "data_version": 3, "goal": "oliver",
                           "features": {"extra_pickups": false, "oliver_seal": false},
                           "partner": "none"})"),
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
      R"({"slot_data_version": 1, "data_version": 3, "goal": "oliver",
          "features": {"extra_pickups": true, "oliver_seal": false}})"));
  for (const char* text : {
           "",
           "not json",
           "[]",
           "{}",
           // The rig's rooms (tools/README.md, "Extended rooms").
           R"({"auto_use_regen_factors": 1})",
           R"({"data_version": 3, "goal": "oliver",
               "features": {"extra_pickups": false, "oliver_seal": false}})",
           R"({"slot_data_version": 2, "data_version": 3, "goal": "oliver",
               "features": {"extra_pickups": false, "oliver_seal": false}})",
           R"({"slot_data_version": "1", "data_version": 3, "goal": "oliver",
               "features": {"extra_pickups": false, "oliver_seal": false}})",
           // An ungated room from before the Seal, data version 1 (data/README.md).
           R"({"slot_data_version": 1, "data_version": 2, "goal": "oliver",
               "features": {"extra_pickups": false}})",
           R"({"slot_data_version": 1, "data_version": 3, "goal": "oliver",
               "features": {"extra_pickups": false}})",
           R"({"slot_data_version": 1, "data_version": 3, "goal": "oliver",
               "features": {"extra_pickups": false, "oliver_seal": "false"}})",
           R"({"slot_data_version": 1, "data_version": 3, "goal": "other",
               "features": {"extra_pickups": false, "oliver_seal": false}})",
           R"({"slot_data_version": 1, "data_version": 3,
               "features": {"extra_pickups": false, "oliver_seal": false}})",
           R"({"slot_data_version": 1, "data_version": 3, "goal": "oliver", "features": {}})",
           R"({"slot_data_version": 1, "data_version": 3, "goal": "oliver",
               "features": {"extra_pickups": 0, "oliver_seal": false}})",
           R"({"slot_data_version": 1, "data_version": 3, "goal": "oliver", "features": []})",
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
