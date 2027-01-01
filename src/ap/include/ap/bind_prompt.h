// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_BIND_PROMPT_H_
#define SRC_AP_INCLUDE_AP_BIND_PROMPT_H_

#include <optional>
#include <string>

#include "ap/new_game.h"
#include "ap/save_binding.h"
#include "base/error.h"
#include "ue/game_thread.h"

namespace cvap::ap {

// Keep the whole view with the controls that displayed it. While waiting, only Back is
// available. For an offer, show the full seed and slot name and how many unbound checks
// confirmation will merge. Never display the request, save ID or numeric identifiers.
struct BindPromptView {
  BindRequest request;
  std::optional<BindOffer> offer;

  bool operator==(const BindPromptView&) const = default;
};

// One game-thread prompt per unbound character's dialog. Discard on owner loss or reload.
// Only completed player actions call Submit, Confirm or Back. Close the answered view even
// on failure. If Back from a waiting view loses a race with a new offer, refresh
// that request before answering. To retry, submit fresh drafts on the same character.
class BindPrompt {
 public:
  // Pass the owner captured when the form opened. The prompt retains no draft.
  [[nodiscard]] Result<BindPromptView> Submit(ue::GameThread thread, const BindOwner& owner,
                                              std::string server, std::string slot,
                                              std::string password);
  // Update only this submission's controls when the runtime processes events.
  [[nodiscard]] Result<BindPromptView> Refresh(ue::GameThread thread, const BindRequest& request);

  // Answer exactly the view the player saw. Back cancels a waiting request or declines
  // the displayed offer. An earlier view cannot answer a newer one.
  [[nodiscard]] Result<void> Confirm(ue::GameThread thread, const BindPromptView& shown);
  [[nodiscard]] Result<void> Back(ue::GameThread thread, const BindPromptView& shown);

 private:
  std::optional<BindPromptView> current_;
};

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_BIND_PROMPT_H_
