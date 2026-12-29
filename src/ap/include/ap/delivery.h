// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_DELIVERY_H_
#define SRC_AP_INCLUDE_AP_DELIVERY_H_

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "gml/archipelago/items.h"

#include "base/error.h"
#include "cv/grants.h"

namespace cvap::ap {

// How a received item reaches the game (docs/scope.md, "Regen logic").
enum class GrantKind : uint8_t {
  kArticle,     // the article into inventory, `count` copies per receipt
  kActivation,  // a Regen Activation Factor: the consumable, or the heal level in auto mode
  kExtension,   // a Regen Extension Factor: the consumable, or the usage level in auto mode
  kSeal,        // mod state: the applied receipt is the Seal (OliverSealReceived); no game effect
};

struct Delivery {
  std::string_view asset;  // the census package path
  int32_t count = 1;
  GrantKind kind = GrantKind::kArticle;
};

// The room's `auto_use_regen_factors` option, known once the slot has connected.
enum class RegenMode : uint8_t { kUnknown, kManual, kAuto };

// Reasons the library stores with a held item, for the player.
inline constexpr std::string_view kUnknownItemReason = "this mod version cannot give this item";
inline constexpr std::string_view kNotGivenReason = "the game did not give the item";
inline constexpr std::string_view kRegenModeReason = "waiting for the room's Regen setting";
inline constexpr std::string_view kRegenCapReason = "beyond the highest Regen level";
inline constexpr std::size_t kMaxReasonBytes =
    std::max({kUnknownItemReason.size(), kNotGivenReason.size(), kRegenModeReason.size(),
              kRegenCapReason.size()});

// Reads `auto_use_regen_factors` (a boolean, or 0 or 1) from the Connected slot data. An absent
// option is manual use, the default; slot data that doesn't parse is kUnknown.
[[nodiscard]] RegenMode ParseRegenMode(std::string_view slot_data);

// The most `binding.Encode()` can grow when the game reports `item` of a `mode` batch, whatever
// the outcome (applied, found or held with a reason of at most kMaxReasonBytes), from the
// library specification's bounds (research/save.md, "Held Found budget").
[[nodiscard]] std::size_t DeliveryGrowth(const gml::archipelago::SaveBinding& binding,
                                         gml::archipelago::ItemBatch::Mode mode,
                                         const gml::archipelago::Item& item);

enum class Grant : uint8_t {
  kApplied,  // the game gave what was asked, or the player already has the unique item
  kPartial,  // the game gave fewer: applied once, never retried (docs/scope.md)
  kNotGiven  // an error or no increase: held with kNotGivenReason
};

// A zero increase alone does not prove the game accepted a grant.
[[nodiscard]] Grant Classify(int32_t requested, const Result<cv::GrantResult>& result);

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_DELIVERY_H_
