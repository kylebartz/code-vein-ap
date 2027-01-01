// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/generated.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>

#include "gml/archipelago/items.h"

#include "ap/delivery.h"
#include "ap/rig.h"
#include "cv/bosses.h"
#include "cv/chests.h"
#include "cv/collected_triggers.h"
#include "cv/events.h"
#include "cv/pickups.h"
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

// The five preview placements by their catalog keys (research/checks-rcu.md), whose bits older
// builds saved. Only the Coin's catalog entry names a feature, `extra_pickups` (data/catalog.json).
struct Named {
  Ground placement;
  std::string_view game_key;
};
constexpr std::array kNamed{
    Named{.placement = Ground::kAdd4, .game_key = "St02_Underpass_GameBP.BP_FieldTriggerItem_Add4"},
    Named{.placement = Ground::kUc4, .game_key = "St02_Underpass_GameBP.FieldTrigger_Item_UC4"},
    Named{.placement = Ground::kCoin, .game_key = "St02_Underpass_GameBP.FieldTrigger_Item_C11_12"},
    Named{.placement = Ground::kFirstChest, .game_key = "St02_Underpass_GameBP.BP_ItemBox2_1139"},
    Named{.placement = Ground::kOliver, .game_key = "Boss_St02"},
};
static_assert(data::kLocations.size() == kPlacementCount);

// Each catalog location's placement, by index into kLocations: a named one's own bit, the others
// the next bits in check ID order.
constexpr std::array<Ground, kPlacementCount> kPlacementOf = [] {
  std::array<Ground, kPlacementCount> placements{};
  auto next = static_cast<uint8_t>(kNamed.size());
  for (std::size_t index = 0; index < placements.size(); ++index) {
    const auto named =
        std::ranges::find(kNamed, data::kLocations.at(index).game_key, &Named::game_key);
    placements.at(index) = named != kNamed.end() ? named->placement : static_cast<Ground>(next++);
  }
  return placements;
}();
// Every named placement is in the catalog, and the bits are distinct.
static_assert(std::ranges::all_of(kNamed, [](const Named& named) {
  return std::ranges::contains(kPlacementOf, named.placement) &&
         std::ranges::contains(data::kLocations, named.game_key, &data::Location::game_key);
}));
static_assert([] {
  GroundSet bits = 0;
  for (const Ground placement : kPlacementOf) bits |= Bit(placement);
  return bits == (kLegacyPlacements | kExtraPlacements);
}());

// The placements of `kind` in catalog order; all of them for no kind.
template <data::LocationKind... Kinds>
constexpr auto PlacementsOf() {
  constexpr auto kMatches = [](const data::Location& location) {
    return sizeof...(Kinds) == 0 || ((location.kind == Kinds) || ...);
  };
  std::array<Ground, std::ranges::count_if(data::kLocations, kMatches)> placements{};
  std::size_t count = 0;
  for (std::size_t index = 0; index < data::kLocations.size(); ++index) {
    if (kMatches(data::kLocations.at(index))) placements.at(count++) = kPlacementOf.at(index);
  }
  return placements;
}
constexpr auto kReported = PlacementsOf<>();
constexpr auto kGround = PlacementsOf<data::LocationKind::kGround>();
constexpr auto kChests = PlacementsOf<data::LocationKind::kChest>();
// cv/'s tables hold the catalog's ground items and chests (cv/pickups.h, cv/chests.h).
static_assert(kGround.size() == cv::kMaxGroundRules);
static_assert(kChests.size() == std::tuple_size_v<cv::ChestRules>);
static_assert(kGround.size() == cv::kMaxCollectedPlacements);

constexpr const data::Location& Find(Ground placement) {
  return data::kLocations.at(
      static_cast<std::size_t>(std::ranges::find(kPlacementOf, placement) - kPlacementOf.begin()));
}

// The placement of `kind` whose catalog key is `level.actor`.
std::optional<Ground> PlacementOf(data::LocationKind kind, std::string_view level,
                                  std::string_view actor) {
  const auto found = std::ranges::find_if(data::kLocations, [&](const data::Location& entry) {
    return entry.kind == kind && entry.game_key.size() == level.size() + 1 + actor.size() &&
           entry.game_key.starts_with(level) && entry.game_key[level.size()] == '.' &&
           entry.game_key.ends_with(actor);
  });
  if (found == data::kLocations.end()) return std::nullopt;
  return kPlacementOf.at(static_cast<std::size_t>(found - data::kLocations.begin()));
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

std::span<const Ground> ReportedPlacements() { return kReported; }

std::span<const Ground> GroundPlacements() { return kGround; }

std::span<const Ground> ChestPlacements() { return kChests; }

std::optional<Ground> BossOf(std::string_view defeat_symbol) {
  const data::Location* found = data::FindLocation(defeat_symbol);
  if (found == nullptr || found->kind != data::LocationKind::kBoss) return std::nullopt;
  return kPlacementOf.at(static_cast<std::size_t>(found - data::kLocations.data()));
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
  const std::string_view key = Find(placement).game_key;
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
