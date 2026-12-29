// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/outbound_row.h"

#include <format>
#include <optional>
#include <string>
#include <string_view>

#include "gml/archipelago/location_cache.h"

namespace cvap::ap {
namespace {

// The game name the apworld registers (apworld/codevein/__init__.py).
constexpr std::string_view kOwnGame = "Code Vein";
constexpr std::string_view kPending = "Item details pending";
constexpr std::string_view kAnotherPlayer = "another player";

// LocationContents::flags: 1 progression, 2 useful, 4 trap.
constexpr unsigned kProgressionFlag = 1;
constexpr unsigned kUsefulFlag = 2;
constexpr unsigned kTrapFlag = 4;

// The precedence of Archipelago's own text client for combined flags: progression, then useful,
// then trap, else filler (NetUtils.py, JSONtoTextParser._handle_item_name).
OutboundIcon IconFor(unsigned flags) {
  if ((flags & kProgressionFlag) != 0) return OutboundIcon::kProgression;
  if ((flags & kUsefulFlag) != 0) return OutboundIcon::kUseful;
  if ((flags & kTrapFlag) != 0) return OutboundIcon::kTrap;
  return OutboundIcon::kFiller;
}

RecipientGame GameOf(std::string_view game) {
  if (game.empty()) return RecipientGame::kUnknown;
  return game == kOwnGame ? RecipientGame::kCodeVein : RecipientGame::kOther;
}

}  // namespace

std::optional<OutboundRow> SelectOutboundRow(
    const std::optional<gml::archipelago::LocationContents>& contents) {
  if (!contents) {
    return OutboundRow{.text = std::string(kPending),
                       .icon = OutboundIcon::kPending,
                       .recipient_game = RecipientGame::kUnknown,
                       .game = {},
                       .details_pending = true};
  }
  if (contents->own_world) return std::nullopt;

  const std::string_view item =
      contents->item_name.empty() ? kPending : std::string_view(contents->item_name);
  const std::string_view player =
      contents->player_name.empty() ? kAnotherPlayer : std::string_view(contents->player_name);
  return OutboundRow{
      .text = std::format("{} for {}", item, player),
      .icon = IconFor(contents->flags),
      .recipient_game = GameOf(contents->game),
      .game = contents->game,
      .details_pending = contents->item_name.empty() || contents->player_name.empty()};
}

std::string CollectionNotice(const OutboundRow& row, bool queued) {
  return queued ? std::format("{} (sends when connected)", row.text) : row.text;
}

}  // namespace cvap::ap
