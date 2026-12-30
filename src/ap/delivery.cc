// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/delivery.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "gml/archipelago/client.h"
#include "gml/archipelago/items.h"
#include "gml/archipelago/session.h"
#include "gml/mod.h"

#include "ap/chat_feed.h"
#include "ap/generated.h"
#include "ap/rig.h"
#include "ap/runtime.h"
#include "base/entry.h"
#include "base/error.h"
#include "cv/grants.h"
#include "cv/save_record.h"
#include "ue/game_thread.h"

namespace cvap::ap::runtime {

namespace {

using Mode = archipelago::ItemBatch::Mode;

struct Outcome {
  bool applied = false;
  archipelago::HoldKind kind = archipelago::HoldKind::kTemporary;
  std::string_view reason;
  // Why the game gave nothing, for the log only: the binding keeps `reason`.
  std::string cause;
};

}  // namespace

// File-local functions are static, not in the anonymous namespace: the lambdas they hand to
// std::function would otherwise put the folder-dependent namespace's name in the release DLL
// (cmake/package.cmake).

static Outcome Applied() {
  return {.applied = true, .kind = archipelago::HoldKind::kTemporary, .reason = {}, .cause = {}};
}

static Outcome Hold(archipelago::HoldKind kind, std::string_view reason, std::string cause = {}) {
  return {.applied = false, .kind = kind, .reason = reason, .cause = std::move(cause)};
}

static std::string_view Name(Mode mode) {
  switch (mode) {
    case Mode::kCatchUp:
      return "catch-up";
    case Mode::kLive:
      return "live";
    case Mode::kRetry:
      return "retry";
    case Mode::kFound:
      return "found";
  }
  return "unknown";
}

// The receipts of one factor kind this save has, counting own-world grants not yet matched to
// a server entry, plus the one being applied (docs/scope.md, "Regen logic").
static int64_t RegenTarget(const archipelago::Client& client, int64_t item) {
  const auto binding = client.Binding();
  int64_t count = 1;
  for (const auto& entry : client.ReceivedItems()) {
    if (entry.item == item && binding.Received(entry.index)) ++count;
  }
  for (const auto& pickup : binding.pickups) {
    if (pickup.item == item) ++count;
  }
  return count;
}

static Outcome OutcomeOf(int32_t requested, const Result<cv::GrantResult>& result,
                         const archipelago::Item& item) {
  const auto& host = gml::mod::CurrentHost();
  if (result && !result->notice) {
    host.Error("Archipelago: item {} was given without its notice: {}", item.item,
               result->notice.error().message);
  }
  switch (Classify(requested, result)) {
    case Grant::kApplied:
      return Applied();
    case Grant::kPartial:
      // The vanilla limit stands: the delivery is applied once and never retried.
      host.Info("Archipelago: item {} gave {} of {} requested", item.item, result->added,
                requested);
      return Applied();
    case Grant::kNotGiven:
      break;
  }
  return Hold(archipelago::HoldKind::kTemporary, kNotGivenReason,
              result ? std::string("the game added none") : result.error().message);
}

static Outcome ApplyRegen(ue::GameThread game_thread, const Saves& state,
                          const archipelago::Client& client, const Delivery& delivery,
                          const archipelago::Item& item) {
  if (state.regen_mode == RegenMode::kUnknown) {
    return Hold(archipelago::HoldKind::kTemporary, kRegenModeReason);
  }
  const bool activation = delivery.kind == GrantKind::kActivation;
  const int64_t target = RegenTarget(client, item.item);
  if (target > (activation ? cv::kMaxActivationLevel : cv::kMaxExtensionLevel)) {
    return Hold(archipelago::HoldKind::kUnsupported, kRegenCapReason);
  }
  const auto result =
      cv::EnsureRegeneration(game_thread, delivery.asset, static_cast<int32_t>(target));
  return OutcomeOf(1, result, item);
}

static Outcome Apply(ue::GameThread game_thread, const Saves& state,
                     const archipelago::Client& client, const archipelago::Item& item) {
  const auto delivery = RigChecks(state) ? RigDelivery(item.item) : GeneratedDelivery(item.item);
  if (!delivery) return Hold(archipelago::HoldKind::kUnsupported, kUnknownItemReason);
  // The binding records the applied receipt, which is the Seal itself (docs/scope.md).
  if (delivery->kind == GrantKind::kSeal) return Applied();
  if (delivery->kind != GrantKind::kArticle && state.regen_mode != RegenMode::kManual) {
    return ApplyRegen(game_thread, state, client, *delivery, item);
  }
  return OutcomeOf(delivery->count, cv::Give(game_thread, delivery->asset, delivery->count), item);
}

[[nodiscard]] static bool Report(archipelago::Client& client, const PendingReport& report) {
  const auto& item = report.item;
  const std::string reason(report.reason);
  if (report.mode == Mode::kFound) {
    return report.applied ? client.MarkFound(item.location)
                          : client.MarkFoundHeld(item.location, report.kind, reason);
  }
  return report.applied ? client.MarkApplied(item.index)
                        : client.MarkHeld(item.index, report.kind, reason);
}

static DeliveryStatus ChatOutcome(const PendingReport& report) {
  if (report.applied) return DeliveryStatus::kApplied;
  if (report.reason == kNotGivenReason) return DeliveryStatus::kNotGiven;
  if (report.reason == kRegenModeReason) return DeliveryStatus::kRegenMode;
  if (report.reason == kRegenCapReason) return DeliveryStatus::kRegenCap;
  return DeliveryStatus::kUnknownItem;
}

// Records the report, or keeps it for a repeat that never repeats the game effect.
[[nodiscard]] static Result<void> Record(Saves& state, archipelago::Client& client,
                                         PendingReport report) {
  if (Report(client, report)) {
    state.pending_report.reset();
    if (!report.applied && report.kind == archipelago::HoldKind::kTemporary) {
      state.temporary_holds = true;
    }
    if (report.mode == Mode::kCatchUp && report.applied) {
      ++state.catch_up_applied;
    } else {
      entry::Run("recording a delivery in chat", [&] {
        state.chat.Recorded({.item = report.item, .status = ChatOutcome(report)});
      });
    }
    // The binding now holds the Seal; OliverEntryOf reads it again.
    if (report.applied && !RigChecks(state) &&
        GeneratedDelivery(report.item.item).value_or(Delivery{}).kind == GrantKind::kSeal) {
      state.seal_received.reset();
      state.gate_due = true;
      state.gate_wait_ticks = 0;
    }
    return {};
  }
  // The failure keeps the snapshot blocked until a repeat records it.
  state.pending_report = report;
  return Fail("Archipelago did not record the delivery report. It is repeated without the grant");
}

static void LogOutcome(const PendingReport& report, std::string_view cause = {}) {
  const auto& host = gml::mod::CurrentHost();
  const auto& item = report.item;
  if (!report.applied && !cause.empty()) {
    host.Error("Archipelago: held {} item {} from location {}: {} ({})", Name(report.mode),
               item.item, item.location, report.reason, cause);
  } else if (!report.applied) {
    host.Info("Archipelago: held {} item {} from location {}: {}", Name(report.mode), item.item,
              item.location, report.reason);
  } else if (report.mode != Mode::kCatchUp) {
    host.Info("Archipelago: gave {} item {} from location {}", Name(report.mode), item.item,
              item.location);
  }
}

[[nodiscard]] static Result<void> Deliver(ue::GameThread game_thread, Saves& state, Mode mode,
                                          const archipelago::Item& item) {
  const auto binding = state.client->Binding();
  const std::size_t growth = DeliveryGrowth(binding, mode, item);
  const std::size_t size = binding.Encode().size();
  if (size > cv::kSaveRecordLimit || growth > cv::kSaveRecordLimit - size) {
    // Nothing runs: the item stays first in the library until the character is loaded again.
    state.delivery_full = true;
    return Fail("the character binding has no room for the next item. Deliveries stop");
  }
  std::optional<PendingReport> recorded;
  std::string cause;
  const auto delivered =
      ApplyWithBinding(game_thread, state, growth, [&](archipelago::Client& client) {
        auto outcome = Apply(game_thread, state, client, item);
        cause = std::move(outcome.cause);
        recorded = PendingReport{.mode = mode,
                                 .item = item,
                                 .applied = outcome.applied,
                                 .kind = outcome.kind,
                                 .reason = outcome.reason,
                                 .growth = growth};
        return Record(state, client, *recorded);
      });
  if (recorded && !state.pending_report) LogOutcome(*recorded, cause);
  return delivered;
}

[[nodiscard]] static Result<void> RepeatReport(ue::GameThread game_thread, Saves& state) {
  const PendingReport report = *state.pending_report;
  const auto repeated =
      ApplyWithBinding(game_thread, state, report.growth,
                       [&](archipelago::Client& client) { return Record(state, client, report); });
  if (repeated && !state.pending_report) LogOutcome(report);
  // The first failure was logged; a repeat that fails again stays quiet.
  if (!repeated && state.pending_report) return {};
  return repeated;
}

static void SummarizeCatchUp(Saves& state) {
  if (const auto count = std::exchange(state.catch_up_applied, 0); count != 0) {
    gml::mod::CurrentHost().Info("Archipelago: received {} items while away", count);
    entry::Run("summarizing deliveries in chat", [&] { state.chat.Summarize({.applied = count}); });
  }
}

[[nodiscard]] static Result<void> RequireDeliveryReady(ue::GameThread game_thread,
                                                       const Saves& state) {
  if (!state.client || !state.slot || !state.connection || state.applying || state.preparing ||
      state.departing || state.log_validation || state.log_blocked || state.retry_grant_report ||
      state.delivery_full || (state.snapshot_blocked && !state.pending_report)) {
    return Fail("no character ready for deliveries");
  }
  if (!state.client->Binding().Bound()) return Fail("the character is not bound to a slot");
  const auto field = RequireAttachedField(game_thread, *state.slot);
  if (!field) return field;
  return cv::GrantReady(game_thread);
}

bool DeliveryPending(Saves& state) {
  if (!state.client || !state.slot || state.delivery_full) return false;
  if (state.pending_report || state.client->PendingCount() != 0) return true;
  // With temporary holds only, look for the next safe point about once a second.
  constexpr uint32_t kHoldCheckTicks = 60;
  return state.temporary_holds && ++state.hold_check_ticks % kHoldCheckTicks == 0;
}

ue::Step DeliverOnGameThread(ue::GameThread game_thread) {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  state.delivery_queued = false;
  const bool ready = RequireDeliveryReady(game_thread, state).has_value();
  const bool was_ready = std::exchange(state.delivery_ready, ready);
  // Waiting for a safe state holds nothing: the items stay in the library.
  if (!ready) return ue::Step::kDone;
  // A return to a safe state is where held items may fit again.
  if (!was_ready && std::exchange(state.temporary_holds, false)) state.client->RetryHeld();

  bool more = false;
  entry::Run("delivering Archipelago items", [&]() -> Result<void> {
    if (state.pending_report) return RepeatReport(game_thread, state);
    const auto batch = state.client->PendingItems(1);
    if (batch.items.empty()) {
      SummarizeCatchUp(state);
      return {};
    }
    // The library can list the server's items before the mod sees the room's options with them.
    if (batch.mode != Mode::kFound && !state.room_regen) return {};
    // Nor does a generated room's item reach the game before slot data the mod can read.
    if (!RigChecks(state) && !state.slot_compatible) return {};
    if (batch.mode != Mode::kCatchUp) SummarizeCatchUp(state);
    const auto delivered = Deliver(game_thread, state, batch.mode, batch.items.front());
    more = delivered.has_value() && batch.remaining != 0;
    // The job stops after the last item, so the backlog's summary is due now.
    if (delivered && batch.remaining == 0) SummarizeCatchUp(state);
    return delivered;
  });
  state.delivery_queued = more;
  return more ? ue::Step::kMore : ue::Step::kDone;
}

bool OnConnected(Saves& state, const ev::Connected& connected) {
  state.regen_mode = ParseRegenMode(connected.slot_data);
  state.room_regen = state.regen_mode;
  state.room_compatible = SlotCompatible(connected.slot_data);
  state.slot_compatible = *state.room_compatible;
  // A declined room's Connected follows its proposal: only the bound character's room says
  // whether its Coin is a check and whether Oliver needs his Seal.
  const auto binding = state.client ? state.client->Binding() : archipelago::SaveBinding{};
  const bool bound = binding.Bound();
  state.room_extra_pickups.reset();
  state.room_oliver_seal.reset();
  if (bound) {
    state.room_extra_pickups = ExtraPickups(connected.slot_data);
    state.room_oliver_seal = OliverSeal(connected.slot_data);
  }
  state.extra_pickups = state.room_extra_pickups;
  state.oliver_seal = state.room_oliver_seal;
  state.room_partner.reset();
  if (bound) {
    state.room_partner = ParsePartner(connected.slot_data);
    if (!state.room_partner && !RigChecks(state) && state.slot_compatible) {
      gml::mod::CurrentHost().Error(
          "Archipelago: could not read the room's partner setting; the partner is left as is");
    }
  }
  state.partner = state.room_partner;
  state.partner_due = true;
  state.gate_due = true;
  state.gate_wait_ticks = 0;
  if (state.regen_mode == RegenMode::kUnknown) {
    gml::mod::CurrentHost().Error("Archipelago: could not read the room's Regen setting");
  }
  // Held items waiting for the room's options or a live list are due again.
  if (state.client) state.client->RetryHeld();
  return bound && binding.seed == connected.seed && binding.slot == connected.slot;
}

void OnDisconnected(Saves& state) {
  state.room_regen.reset();
  state.room_compatible.reset();
  state.room_extra_pickups.reset();
  state.room_oliver_seal.reset();
  state.room_partner.reset();
}

void ResetDelivery(Saves& state) {
  // Also reached by deferred departure and Stop, before any later attachment.
  state.chat.Reset();
  state.chat_open = false;
  state.chat_travel = ChatTravel::kNone;
  if (!state.client) state.last_chat_connection = 0;

  state.pending_report.reset();
  state.retry_grant_report.reset();
  // The next character on the same connection follows its room.
  state.regen_mode = state.room_regen.value_or(RegenMode::kUnknown);
  state.slot_compatible = state.room_compatible.value_or(false);
  state.extra_pickups = state.room_extra_pickups;
  state.oliver_seal = state.room_oliver_seal;
  state.partner = state.room_partner;
  state.partner_due = true;
  state.partner_in_field = false;
  state.partner_removal.reset();
  state.gate_due = true;
  state.gate_wait_ticks = 0;
  state.catch_up_applied = 0;
  state.delivery_ready = false;
  state.temporary_holds = false;
  state.hold_check_ticks = 0;
  state.delivery_full = false;
}

}  // namespace cvap::ap::runtime
