// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/generated.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "gml/archipelago/items.h"

#include "ap/delivery.h"
#include "ap/rig.h"
#include "cv/bosses.h"
#include "cv/events.h"
#include "nlohmann/json.hpp"
#include "nlohmann/json_fwd.hpp"
#include "shared-data/shared_data.h"

namespace cvap::ap {

namespace {

namespace data = shared_data;
namespace archipelago = gml::archipelago;

// The catalog's one seal, Oliver's (data/catalog.json).
static_assert(std::ranges::count(data::kItems, data::ItemKind::kSeal, &data::Item::kind) == 1);
constexpr int64_t kOliverSeal =
    std::ranges::find(data::kItems, data::ItemKind::kSeal, &data::Item::kind)->id;

// The placements by their catalog placement keys and kinds (research/checks-rcu.md). Only the
// Coin's catalog entry names a feature, `extra_pickups` (data/catalog.json).
struct Placement {
  Ground placement;
  std::string_view game_key;
  data::LocationKind kind;
};
constexpr std::array kPlacements{
    Placement{.placement = Ground::kAdd4,
              .game_key = "St02_Underpass_GameBP.BP_FieldTriggerItem_Add4",
              .kind = data::LocationKind::kGround},
    Placement{.placement = Ground::kUc4,
              .game_key = "St02_Underpass_GameBP.FieldTrigger_Item_UC4",
              .kind = data::LocationKind::kGround},
    Placement{.placement = Ground::kFirstChest,
              .game_key = "St02_Underpass_GameBP.BP_ItemBox2_1139",
              .kind = data::LocationKind::kChest},
    Placement{
        .placement = Ground::kOliver, .game_key = "Boss_St02", .kind = data::LocationKind::kBoss},
    Placement{.placement = Ground::kCoin,
              .game_key = "St02_Underpass_GameBP.FieldTrigger_Item_C11_12",
              .kind = data::LocationKind::kGround},
};
static_assert(kPlacements.size() == kReported.size());
// The ground placements are the ground entries, and only they.
static_assert(std::ranges::all_of(kReported, [](Ground placement) {
  const auto entry = std::ranges::find(kPlacements, placement, &Placement::placement);
  return entry != kPlacements.end() &&
         (entry->kind == data::LocationKind::kGround) == std::ranges::contains(kGround, placement);
}));

constexpr const data::Location& Find(Ground placement) {
  const auto entry = std::ranges::find(kPlacements, placement, &Placement::placement);
  return *std::ranges::find(data::kLocations, entry->game_key, &data::Location::game_key);
}

// Each kind as the catalog has it.
static_assert(std::ranges::all_of(kPlacements, [](const Placement& entry) {
  const auto found = std::ranges::find(data::kLocations, entry.game_key, &data::Location::game_key);
  return found != data::kLocations.end() && found->kind == entry.kind;
}));

// The placement of `kind` whose catalog key is `level.actor`.
std::optional<Ground> PlacementOf(data::LocationKind kind, std::string_view level,
                                  std::string_view actor) {
  const auto found = std::ranges::find_if(kPlacements, [&](const Placement& entry) {
    return entry.kind == kind && entry.game_key.size() == level.size() + 1 + actor.size() &&
           entry.game_key.starts_with(level) && entry.game_key[level.size()] == '.' &&
           entry.game_key.ends_with(actor);
  });
  if (found == kPlacements.end()) return std::nullopt;
  return found->placement;
}

}  // namespace

std::optional<Delivery> GeneratedDelivery(int64_t item) {
  const auto found = std::ranges::lower_bound(data::kItems, item, {}, &data::Item::id);
  if (found == data::kItems.end() || found->id != item) return std::nullopt;
  if (found->kind == data::ItemKind::kSeal) return Delivery{.asset = {}, .kind = GrantKind::kSeal};
  return Delivery{.asset = found->article, .count = found->count, .kind = GrantKind::kArticle};
}

bool OliverSealReceived(const archipelago::SaveBinding& binding,
                        std::span<const archipelago::Item> items) {
  const bool received = std::ranges::any_of(items, [&](const archipelago::Item& item) {
    return item.item == kOliverSeal && binding.Received(item.index);
  });
  return received ||
         std::ranges::contains(binding.pickups, kOliverSeal, &archipelago::PickupGrant::item);
}

std::optional<Ground> GroundPickup(const cv::PickupEvidence& pickup) {
  if (!pickup.held || !pickup.persistent) return std::nullopt;
  return PlacementOf(data::LocationKind::kGround, pickup.level, pickup.actor);
}

std::optional<Ground> OpenedChest(const cv::ChestOpened& opened) {
  if (!opened.award_withheld || opened.hold_value != true) return std::nullopt;
  return PlacementOf(data::LocationKind::kChest, opened.level, opened.actor);
}

std::optional<Ground> BossOf(std::string_view defeat_symbol) {
  const auto found = std::ranges::find_if(kPlacements, [&](const Placement& entry) {
    return entry.kind == data::LocationKind::kBoss && entry.game_key == defeat_symbol;
  });
  if (found == kPlacements.end()) return std::nullopt;
  return found->placement;
}

bool IsGoal(std::string_view defeat_symbol) {
  const auto boss = BossOf(defeat_symbol);
  return boss && GroundLocation(*boss) == data::kGoalLocation;
}

cv::BossRule BossRuleOf(Ground placement) {
  const data::Location& location = Find(placement);
  const std::string_view article =
      std::ranges::lower_bound(data::kItems, location.vanilla_item, {}, &data::Item::id)->article;
  return {.defeat_symbol = location.game_key,
          .article = article.substr(article.rfind('/') + 1),
          .count = location.vanilla_count};
}

GroundActor GroundActorOf(Ground placement) {
  const std::string_view key =
      std::ranges::find(kPlacements, placement, &Placement::placement)->game_key;
  const auto dot = key.find('.');
  return {.level = key.substr(0, dot), .actor = key.substr(dot + 1)};
}

int64_t GroundLocation(Ground placement) { return Find(placement).id; }

bool SlotCompatible(std::string_view slot_data) {
  const auto data = nlohmann::json::parse(slot_data, nullptr, false);
  if (data.is_discarded() || !data.is_object()) return false;
  const auto number = [&](const char* key, int64_t expected) {
    const auto value = data.find(key);
    return value != data.end() && value->is_number_integer() && value->get<int64_t>() == expected;
  };
  if (!number("slot_data_version", 1) || !number("data_version", data::kDataVersion)) return false;
  const auto goal = data.find("goal");
  if (goal == data.end() || !goal->is_string() || goal->get<std::string>() != data::kGoal) {
    return false;
  }
  const auto features = data.find("features");
  if (features == data.end() || !features->is_object()) return false;
  return std::ranges::all_of(data::kFeatures, [&](std::string_view name) {
    const auto feature = features->find(name);
    return feature != features->end() && feature->is_boolean();
  });
}

// A packaged feature's value in compatible slot data, which gives each one as a boolean.
static std::optional<bool> Feature(std::string_view slot_data, std::string_view name) {
  if (!SlotCompatible(slot_data)) return std::nullopt;
  const auto data = nlohmann::json::parse(slot_data, nullptr, false);
  const auto features = data.find("features");
  if (features == data.end()) return std::nullopt;
  const auto value = features->find(name);
  if (value == features->end() || !value->is_boolean()) return std::nullopt;
  return value->get<bool>();
}

std::optional<bool> ExtraPickups(std::string_view slot_data) {
  return Feature(slot_data, "extra_pickups");
}

std::optional<bool> OliverSeal(std::string_view slot_data) {
  return Feature(slot_data, "oliver_seal");
}

std::optional<PartnerSetting> ParsePartner(std::string_view slot_data) {
  if (!SlotCompatible(slot_data)) return std::nullopt;
  const auto data = nlohmann::json::parse(slot_data, nullptr, false);
  const auto partner = data.find("partner");
  if (partner == data.end()) return PartnerSetting::kVanilla;
  if (!partner->is_string()) return std::nullopt;
  const auto& value = partner->get_ref<const std::string&>();
  if (value == "none") return PartnerSetting::kNone;
  if (value == "vanilla") return PartnerSetting::kVanilla;
  return std::nullopt;
}

static bool RigRoom(std::string_view seed, int slot) {
  return seed == kRigSeed && slot == kRigSlot;
}

bool BindingAllowed(bool rig_configured, OwnedChecks owned, bool slot_compatible,
                    std::string_view seed, int slot) {
  if (owned.generated && seed == kRigSeed) return false;
  if (rig_configured || owned.rig) return RigRoom(seed, slot);
  return seed != kRigSeed && slot_compatible;
}

bool BoundRoomMatches(bool rig_configured, std::string_view seed, int slot) {
  return rig_configured ? RigRoom(seed, slot) : seed != kRigSeed;
}

}  // namespace cvap::ap
