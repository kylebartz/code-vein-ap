// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// What the player sees once after collecting another slot's item (docs/scope.md, "Reward
// disclosure and acquisition"; research/pickup-ui.md, "Recommended path for #107 and #123"):
// one passive row, "Hookshot for Alice", chosen from the location's Lookup contents. Pure: the
// widget that shows it is the game layer's.
#ifndef SRC_AP_INCLUDE_AP_OUTBOUND_ROW_H_
#define SRC_AP_INCLUDE_AP_OUTBOUND_ROW_H_

#include <cstdint>
#include <optional>
#include <string>

#include "gml/archipelago/location_cache.h"

namespace cvap::ap {

// The row's icon, by the item's classification.
enum class OutboundIcon : uint8_t {
  kProgression,
  kUseful,
  kTrap,
  kFiller,
  kPending,  // no contents for the location: the classification isn't known
};

// Whose game the recipient plays: another Code Vein player's item can later be shown as the
// game's own article, another game's never.
enum class RecipientGame : uint8_t {
  kCodeVein,
  kOther,
  kUnknown,  // no contents, or no game name in them
};

struct OutboundRow {
  std::string text;  // UTF-8
  OutboundIcon icon = OutboundIcon::kPending;
  RecipientGame recipient_game = RecipientGame::kUnknown;
  std::string game;              // the recipient's game as Lookup names it; empty when unknown
  bool details_pending = false;  // the item's or the recipient's name isn't known yet
};

// The row for a location the caller has established holds another slot's item, from its Lookup
// contents (nullopt: none cached for this seed and slot). Nothing when the contents say the item
// is this slot's own: the native acquisition presents it.
[[nodiscard]] std::optional<OutboundRow> SelectOutboundRow(
    const std::optional<gml::archipelago::LocationContents>& contents);

// The popup text shown once when the player collects the row's location: the row, and whether
// the check still waits for a connection. A sent check needs no word of its own; its
// confirmation is the chat's (docs/scope.md, "Reward disclosure and acquisition").
[[nodiscard]] std::string CollectionNotice(const OutboundRow& row, bool queued);

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_OUTBOUND_ROW_H_
