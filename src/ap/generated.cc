// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/generated.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "ap/delivery.h"
#include "ap/rig.h"
#include "cv/events.h"
#include "nlohmann/json.hpp"
#include "nlohmann/json_fwd.hpp"
#include "shared-data/shared_data.h"

namespace cvap::ap {

namespace {

namespace data = shared_data;

// The placement key of Add4, the one pickup the runtime's check recovery follows
// (research/checks-rcu.md); the catalog names the location by it.
constexpr std::string_view kPickupKey = "St02_Underpass_GameBP.BP_FieldTriggerItem_Add4";

constexpr auto kPickup = std::ranges::find(data::kLocations, kPickupKey, &data::Location::game_key);
static_assert(kPickup != data::kLocations.end() && kPickup->kind == data::LocationKind::kGround);

}  // namespace

std::optional<Delivery> GeneratedDelivery(int64_t item) {
  const auto found = std::ranges::lower_bound(data::kItems, item, {}, &data::Item::id);
  if (found == data::kItems.end() || found->id != item) return std::nullopt;
  return Delivery{.asset = found->article, .count = found->count, .kind = GrantKind::kArticle};
}

int64_t GeneratedPickup() { return kPickup->id; }

bool IsAdd4Pickup(const cv::PickupEvidence& pickup) {
  return (pickup.gained || pickup.held) && pickup.level + "." + pickup.actor == kPickupKey;
}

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
