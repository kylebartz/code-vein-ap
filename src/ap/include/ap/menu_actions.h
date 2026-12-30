// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_MENU_ACTIONS_H_
#define SRC_AP_INCLUDE_AP_MENU_ACTIONS_H_

#include <string>
#include <string_view>

#include "ap/connection_menu.h"
#include "base/error.h"
#include "ue/game_thread.h"

namespace cvap::ap {

// On open or explicit refresh only. This reports the server link, not permission to play.
[[nodiscard]] std::string_view MenuServerStatus(ue::GameThread game_thread,
                                                const BoundCharacter& shown);

// Explicit field menu actions for configured, bound characters. Pass the snapshot the player
// saw. Success hands the request to the library. Its events report the actual connection.
[[nodiscard]] Result<void> RequestMenuDisconnect(ue::GameThread game_thread,
                                                 const BoundCharacter& shown);
[[nodiscard]] Result<void> RequestMenuConnection(ue::GameThread game_thread,
                                                 const BoundCharacter& shown, std::string server,
                                                 std::string password);

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_MENU_ACTIONS_H_
