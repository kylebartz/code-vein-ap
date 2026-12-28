// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/partner.h"

#include <cstdint>
#include <expected>
#include <mutex>
#include <optional>
#include <utility>

#include "ap/generated.h"
#include "ap/runtime.h"
#include "base/entry.h"
#include "base/error.h"
#include "cv/flow.h"
#include "cv/grants.h"
#include "cv/partner.h"
#include "ue/game_thread.h"

namespace cvap::ap {

bool ShouldSetPartnerAside(std::optional<PartnerSetting> setting, std::optional<bool> underground,
                           cv::PartnerRole role) {
  return setting == PartnerSetting::kNone && underground == true &&
         role == cv::PartnerRole::kChosen;
}

bool RemovalStillDue(const PartnerRemoval& removal, std::optional<PartnerSetting> setting,
                     const cv::PartnerReading& now, uint64_t changes) {
  return setting == PartnerSetting::kNone && now.underground == true &&
         now.player == removal.player && now.instance == removal.instance &&
         now.buddy == cv::kNoBuddy && changes == removal.changes;
}

namespace runtime {

namespace {

// How often a due check looks for a safe point: about half a second at 60 frames, which is also
// the native menu's delay between ResetBuddy and BuddyInstanceDestroy (research/story-order.md,
// "Partner").
constexpr uint32_t kPartnerRetryTicks = 30;

// Whether this character's room asks for no partner: a bound character of a generated room, never
// the #19 rig's.
bool Enforced(const Saves& state) {
  return state.partner == PartnerSetting::kNone && state.client && state.slot &&
         state.client->Binding().Bound() && !RigChecks(state) && state.slot_compatible;
}

// The delayed half of the native "no partner" choice, if nothing changed since the reset.
Result<void> FinishRemoval(ue::GameThread game_thread, Saves& state,
                           const cv::PartnerReading& now) {
  const PartnerRemoval removal = *state.partner_removal;
  state.partner_removal.reset();
  if (!RemovalStillDue(removal, state.partner, now, cv::PartnerChanges())) {
    state.partner_due = true;  // look again at what is there now
    return {};
  }
  return cv::DestroyPartnerInstance(game_thread, removal.player);
}

Result<void> CheckPartner(ue::GameThread game_thread, Saves& state) {
  const auto reading = cv::ReadPartner(game_thread);
  if (!reading) return std::unexpected(reading.error());
  if (!*reading) return {};  // no player yet: still due
  if (state.partner_removal) return FinishRemoval(game_thread, state, **reading);

  state.partner_due = false;
  const cv::PartnerRole role = cv::ClassifyPartner((*reading)->buddy, (*reading)->lane_ended);
  if (!ShouldSetPartnerAside(state.partner, (*reading)->underground, role)) return {};

  const uint64_t changes = cv::PartnerChanges();
  if (const Result<void> reset = cv::ResetPartner(game_thread, (*reading)->player); !reset) {
    return reset;
  }
  if ((*reading)->instance) {
    state.partner_removal = PartnerRemoval{
        .player = (*reading)->player, .instance = (*reading)->instance, .changes = changes};
  }
  return cv::ShowPartnerNotice(game_thread, kPartnerNotice);
}

}  // namespace

void QueuePartnerCheck(ue::GameThread game_thread, Saves& state) {
  if (!Enforced(state)) {
    state.partner_due = false;
    state.partner_removal.reset();
    return;
  }
  const bool in_field = cv::InField(game_thread);
  if (in_field && !std::exchange(state.partner_in_field, true)) state.partner_due = true;
  if (!in_field) state.partner_in_field = false;
  if (const uint64_t changes = cv::PartnerChanges(); changes != state.partner_changes) {
    state.partner_changes = changes;
    state.partner_due = true;
  }
  if ((!state.partner_due && !state.partner_removal) || state.partner_queued) return;
  if (++state.partner_wait_ticks < kPartnerRetryTicks) return;
  state.partner_wait_ticks = 0;
  state.partner_queued =
      ue::QueueOnGameThread("Archipelago partner", &PartnerOnGameThread).has_value();
}

ue::Step PartnerOnGameThread(ue::GameThread game_thread) {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  state.partner_queued = false;
  if (!Enforced(state)) return ue::Step::kDone;
  // A mutation needs the character's own quiet Offline field and the grant's safe point: no
  // cutscene, fade, menu or dialog (cv/grants.h).
  if (!RequireAttachedField(game_thread, *state.slot) || !cv::GrantReady(game_thread)) {
    return ue::Step::kDone;
  }
  entry::Run("checking the partner", [&]() -> Result<void> {
    const Result<void> checked = CheckPartner(game_thread, state);
    if (!checked) state.partner_due = false;  // logged once; the next trigger tries again
    return checked;
  });
  return ue::Step::kDone;
}

}  // namespace runtime

}  // namespace cvap::ap
