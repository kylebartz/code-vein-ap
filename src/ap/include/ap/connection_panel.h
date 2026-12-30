// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_CONNECTION_PANEL_H_
#define SRC_AP_INCLUDE_AP_CONNECTION_PANEL_H_

#include <cstdint>
#include <string>

#include "ap/connection_menu.h"
#include "ap/inventory_menu.h"
#include "base/error.h"
#include "cv/connection_panel.h"
#include "ue/game_thread.h"

#ifdef CVAP_DEV
namespace cvap::ap {

struct MenuEdits {
  std::string server;
  std::string password;
};

// One game-thread dialog per unique nonzero menu owner. The native caller keeps
// edits in its controls and clears them whenever the returned effect asks.
class InventoryDialog {
 public:
  InventoryDialog(ue::GameThread thread, std::uint64_t owner);

  InventoryMenu& Input() { return menu_; }
  [[nodiscard]] MenuEffect Refresh(ue::GameThread thread, std::uint64_t owner, Retry retry);

  // Refresh before input. Submit once on release, passing independent retry evidence.
  // Clear editors on error too. A returned action only means local handoff.
  [[nodiscard]] Result<MenuEffect> Submit(ue::GameThread thread, std::uint64_t owner,
                                          MenuTicket ticket, MenuEdits edits,
                                          Retry retry = Retry::kUnknown);

 private:
  std::uint64_t attachment_;
  MenuIdentity shown_;
  InventoryMenu menu_;
};

// One status snapshot and the full verified pair. Empty for other characters.
[[nodiscard]] cv::PanelCaption ReadStatsPreview(ue::GameThread game_thread);

// Text for a fresh field panel. Read once on opening in a queued game-thread job.
[[nodiscard]] cv::PanelCaption ReadConnectionPanelText(ue::GameThread game_thread);

}  // namespace cvap::ap
#endif

#endif  // SRC_AP_INCLUDE_AP_CONNECTION_PANEL_H_
