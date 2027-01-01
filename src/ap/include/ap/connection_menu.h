// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_CONNECTION_MENU_H_
#define SRC_AP_INCLUDE_AP_CONNECTION_MENU_H_

#include <string>
#include <variant>

#include "ue/game_thread.h"

namespace cvap::ap {

struct UnverifiedCharacter {};
struct UnboundCharacter {};
struct BoundCharacter {
  std::string seed;
  std::string slot_name;
  int slot = -1;        // Verify the numeric slot too, never display it in place of the name.
  std::string save_id;  // Opaque character token for confirming actions. Never display or log it.
};
using MenuIdentity = std::variant<UnverifiedCharacter, UnboundCharacter, BoundCharacter>;

// Require the offer and the saved identity to name the same room in native text.
[[nodiscard]] bool DisplayableRoom(const std::string& seed, int slot, const std::string& slot_name);

// Read in a queued game-thread job on field menu open, never per tick (the carrier read scans
// the progress table). Discard on departure. This snapshot cannot identify
// a title row or authorize play (research/connection-ui.md).
[[nodiscard]] MenuIdentity ReadMenuIdentity(ue::GameThread game_thread);

// Compare the full displayed snapshot against fresh evidence before mounting or acting.
[[nodiscard]] bool MatchesPanel(ue::GameThread game_thread, const BoundCharacter& shown);

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_CONNECTION_MENU_H_
