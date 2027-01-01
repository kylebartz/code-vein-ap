// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/bind_prompt.h"

#include <expected>
#include <optional>
#include <string>
#include <utility>

#include "ap/save_binding.h"
#include "base/error.h"
#include "ue/game_thread.h"

namespace cvap::ap {

Result<BindPromptView> BindPrompt::Submit(ue::GameThread thread, const BindOwner& owner,
                                          std::string server, std::string slot,
                                          std::string password) {
  thread.Check();
  if (CurrentBindOwner(thread) != owner) return Fail("reopen the form on the active character");

  current_.reset();
  auto request = RequestUnboundConnection(thread, owner, std::move(server), std::move(slot),
                                          std::move(password));
  if (!request) return std::unexpected(request.error());
  return current_.emplace(BindPromptView{.request = std::move(*request), .offer = std::nullopt});
}

Result<BindPromptView> BindPrompt::Refresh(ue::GameThread thread, const BindRequest& request) {
  thread.Check();
  if (!current_ || current_->request != request) return Fail("the binding request changed");
  current_->offer = PendingBindOffer(thread, request);
  return *current_;
}

Result<void> BindPrompt::Confirm(ue::GameThread thread, const BindPromptView& shown) {
  thread.Check();
  if (current_ != shown || !shown.offer) return Fail("no matching binding offer to confirm");
  current_.reset();
  return ConfirmBindOffer(thread, *shown.offer);
}

Result<void> BindPrompt::Back(ue::GameThread thread, const BindPromptView& shown) {
  thread.Check();
  if (current_ != shown) return Fail("the binding prompt changed");
  if (!shown.offer) {
    // The offer may have arrived before the waiting view refreshed. Keep this
    // request available for Refresh. Back cannot decline an unseen proposal.
    auto cancelled = CancelBindRequest(thread, shown.request);
    if (cancelled) current_.reset();
    return cancelled;
  }
  current_.reset();
  return DeclineBindOffer(thread, *shown.offer);
}

}  // namespace cvap::ap
