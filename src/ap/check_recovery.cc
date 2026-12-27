// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include <algorithm>
#include <cstdint>
#include <expected>
#include <format>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "gml/archipelago/check_log.h"
#include "gml/archipelago/client.h"
#include "gml/archipelago/session.h"
#include "gml/mod.h"

#include "ap/generated.h"
#include "ap/rig.h"
#include "ap/runtime.h"
#include "base/error.h"
#include "cv/events.h"
#include "cv/flow.h"
#include "cv/save.h"
#include "ue/game_thread.h"

namespace cvap::ap::runtime {

bool RigChecks(const Saves& state) { return state.connection && state.connection->delivery_rig; }

int64_t PickupLocation(const Saves& state) {
  return RigChecks(state) ? kRigPickup : GeneratedPickup();
}

bool& PickupForBinding(Saves& state, std::string_view save_id) {
  // Each kind of room has its own evidence, so a pickup taken for one is never reported to the
  // other after the config changes.
  const std::string_view kind = RigChecks(state) ? "rig" : "generated";
  const auto name = std::format("cvap.{}-pickup.binding.v1.{}", kind,
                                archipelago::CheckLog::UnboundFileName(save_id));
  if (auto* pending = gml::mod::CurrentHost().State<bool>(name.c_str()); pending != nullptr) {
    return *pending;
  }
  return state.local_pickups[name];
}

bool OwnsPickup(const Saves& state) {
  return state.slot && state.attached_pickup != nullptr && *state.attached_pickup;
}

bool HasUnreportedPickup(const Saves& state) {
  return OwnsPickup(state) && !state.snapshot_blocked && !state.pickup_reported &&
         !state.log_validation && !state.log_blocked;
}

[[nodiscard]] Result<void> RecordPickup(ue::GameThread game_thread, Saves& state,
                                        const cv::PickupEvidence& pickup) {
  if (state.snapshot_blocked || !state.pickup_eligible || !state.connection ||
      !IsAdd4Pickup(pickup)) {
    return {};
  }
  if (NeedsTitleLoad(state)) {
    const auto& creation = *state.creation;
    if (creation.phase != CreationPhase::kPrepared) return {};
    return KeepPickupForCarrier(game_thread, state, creation.slot,
                                {creation.save_id.data(), creation.save_id.size()});
  }
  if (state.attached_pickup != nullptr && state.slot) {
    const auto field = RequireAttachedField(game_thread, *state.slot);
    if (!field) return field;
    *state.attached_pickup = true;
    return {};
  }
  if (state.new_game && state.created_slot && state.first_snapshot_id) {
    return KeepPickupForCarrier(game_thread, state, *state.created_slot, *state.first_snapshot_id);
  }
  if (state.blocked_pickup) {
    return KeepPickupForCarrier(game_thread, state, state.blocked_pickup->slot,
                                state.blocked_pickup->save_id);
  }
  if (state.attempted && !state.attachment_delayed && !state.awaiting_initial_snapshot) return {};
  const auto offline = cv::IsOffline(game_thread);
  if (!offline) return std::unexpected(offline.error());
  if (!*offline) return {};
  const auto slot = cv::CharacterSlot(game_thread);
  state.unresolved_pickup = !slot;
  if (!slot) return std::unexpected(slot.error());
  if (!AdoptNewSlot(state, *slot)) return {};
  state.provisional_slot = *slot;
  if (std::exchange(state.attachment_delayed, false)) {
    state.attempted = false;
    state.retried_attachment = false;
  }
  return {};
}

static archipelago::CheckResult ReportPickup(const Saves& state, archipelago::Client& client) {
  const auto binding = client.Binding();
  if (binding.Bound() && !BoundRoomMatches(RigChecks(state), binding.seed, binding.slot)) {
    return archipelago::CheckResult::kNoSave;
  }

  // The rig's Test Own Reward differs from the vanilla Awake MJ018. A generated room's own-world
  // item at Add4 is given as well as the vanilla award until M4 suppresses it (docs/scope.md).
  const auto location = PickupLocation(state);
  const auto result = client.Check(location);
  const auto& host = gml::mod::CurrentHost();
  switch (result) {
    case archipelago::CheckResult::kSending:
      host.Info("Archipelago: sending check {}", location);
      break;
    case archipelago::CheckResult::kSavedOffline:
      host.Info("Archipelago: check {} queued for reconnect", location);
      break;
    case archipelago::CheckResult::kSavedUnbound:
      host.Info("Archipelago: check {} queued for this unbound character", location);
      break;
    case archipelago::CheckResult::kNoSave:
      host.Error("Archipelago: check {} has no attached character", location);
      break;
    case archipelago::CheckResult::kRetryGrantReport:
      // ReportActivePickup logs the first; the repeats each tick stay quiet.
      break;
  }
  return result;
}

void ReportActivePickup(Saves& state) {
  if (!state.client || !HasUnreportedPickup(state)) return;
  // Deliveries and saves wait until the same report is recorded; the grant is never repeated.
  if (ReportPickup(state, *state.client) == archipelago::CheckResult::kRetryGrantReport) {
    if (!state.retry_grant_report) {
      gml::mod::CurrentHost().Error("Archipelago: check {} is logged; repeating its grant report",
                                    PickupLocation(state));
    }
    state.retry_grant_report = PickupLocation(state);
    return;
  }
  state.retry_grant_report.reset();
  // Check can accept an offline check in memory while the library cannot write its log.
  // Keep the evidence until a fresh client reads it from the bound slot's log.
  state.pickup_reported = true;
}

void ReportDepartingPickup(Saves& state) {
  if (!state.log_blocked && state.attached_pickup != nullptr && *state.attached_pickup) {
    (void)ReportPickup(state, *state.client);
  }
}

ue::Step SendPickupOnGameThread(ue::GameThread game_thread) {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  state.pickup_queued = false;
  if (state.departing) {
    if (state.log_validation) return ue::Step::kDone;
    ReportDepartingPickup(state);
    state.attached_pickup = nullptr;
    state.departing = false;
    Detach(state, true);
  } else if (cv::InField(game_thread)) {
    ReportActivePickup(state);
  }
  return ue::Step::kDone;
}

void ReconcilePickup(Saves& state, const archipelago::Client& client, bool bound) {
  if (state.attached_pickup == nullptr) return;
  state.pickup_reported = client.Collected(PickupLocation(state));
  if (state.pickup_reported) {
    // An unbound check still needs the recovery copy while it is merged into the slot log.
    *state.attached_pickup = !bound;
  }
}

void ValidateLogStep(Saves& state) {
  auto& validation = *state.log_validation;
  const auto remaining =
      validation.events.size() - std::min(validation.events.size(), kEventsPerStep);
  while (validation.events.size() > remaining) {
    const auto& event = validation.events.back();
    const auto* log = std::get_if<ev::Log>(&event);
    if (!state.log_blocked && log != nullptr && log->level == ev::Log::Level::kError) {
      // Connecting could merge an unreadable unbound log into a different room's slot.
      state.log_blocked = true;
      state.failed_unbound_log = validation.save_id;
      gml::mod::CurrentHost().Error(
          "Archipelago could not read the unbound check log. Restore access and reload");
    } else {
      ReportDiagnostic(event, BindingDiagnostic::kDefault);
    }
    validation.events.pop_back();
  }
  if (validation.events.empty()) state.log_validation.reset();
}

ue::Step ValidateLogOnGameThread(ue::GameThread game_thread) {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  state.log_validation_queued = false;
  if (!state.log_validation || (!state.departing && (!state.slot || !cv::InField(game_thread)))) {
    return ue::Step::kDone;
  }

  ValidateLogStep(state);
  if (state.log_validation) {
    state.log_validation_queued = true;
    return ue::Step::kMore;
  }
  ConnectAttached(state);
  return ue::Step::kDone;
}

}  // namespace cvap::ap::runtime
