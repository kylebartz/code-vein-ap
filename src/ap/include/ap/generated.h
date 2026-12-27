// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_GENERATED_H_
#define SRC_AP_INCLUDE_AP_GENERATED_H_

#include <cstdint>
#include <optional>
#include <string_view>

#include "ap/delivery.h"
#include "cv/events.h"

namespace cvap::ap {

// A room the apworld generated from the shared catalog (data/README.md), which a character joins
// without `checks=delivery-rig`. Its IDs never overlap the #19 rig's (data/README.md, "ID
// allocation").

// The shared item's article and grant count; every preview item is a plain article.
[[nodiscard]] std::optional<Delivery> GeneratedDelivery(int64_t item);

// The catalog location the mod reports in a generated room for the Add4 pickup; the rig reports
// the same pickup as kRigPickup.
[[nodiscard]] int64_t GeneratedPickup();

// Whether gain or hold-only evidence is of the Add4 placement, the one pickup check recovery
// follows, matched by the catalog's placement key: the UC4 pickup of the same Awake MJ018 stays
// unreported until the mod observes more locations.
[[nodiscard]] bool IsAdd4Pickup(const cv::PickupEvidence& pickup);

// Whether the Connected slot data follows the preview contract the mod was built with
// (data/README.md, "Preview slot data contract"): slot data version 1, the packaged data version,
// the catalog's goal and an explicit boolean for every packaged feature.
[[nodiscard]] bool SlotCompatible(std::string_view slot_data);

// The checks an unbound character has logged or holds as pending evidence, by kind of room.
struct OwnedChecks {
  bool rig = false;
  bool generated = false;
};

// Whether an unbound character may bind to the proposed slot. Rig checks, logged or configured,
// stay in Vein's slot of the #19 room; any other character binds only to a generated room with
// compatible slot data, so neither kind of check is reported to the other kind of room.
[[nodiscard]] bool BindingAllowed(bool rig_configured, OwnedChecks owned, bool slot_compatible,
                                  std::string_view seed, int slot);

// Whether a bound character's room takes the configured kind of checks.
[[nodiscard]] bool BoundRoomMatches(bool rig_configured, std::string_view seed, int slot);

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_GENERATED_H_
