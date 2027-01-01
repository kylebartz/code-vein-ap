// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include <algorithm>
#include <array>
#include <cstdint>
#include <expected>
#include <format>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "gml/archipelago/check_log.h"
#include "gml/archipelago/client.h"
#include "gml/archipelago/session.h"
#include "gml/mod.h"

#include "ap/generated.h"
#include "ap/new_game.h"
#include "ap/outbound_row.h"
#include "ap/rig.h"
#include "ap/runtime.h"
#include "base/entry.h"
#include "base/error.h"
#include "cv/bosses.h"
#include "cv/chests.h"
#include "cv/events.h"
#include "cv/flow.h"
#include "cv/grants.h"
#include "cv/pickups.h"
#include "cv/save.h"
#include "ue/game_thread.h"

namespace cvap::ap::runtime {

bool RigChecks(const Saves& state) { return state.connection && state.connection->delivery_rig; }

NewGameMode ConsentMode(const Saves& state) {
  return RigChecks(state) ? NewGameMode::kDeliveryRig : NewGameMode::kGenerated;
}

std::optional<int64_t> PickupLocation(const Saves& state, Ground placement) {
  if (!RigChecks(state)) return GroundLocation(placement);
  if (placement == Ground::kAdd4) return kRigPickup;
  return std::nullopt;
}

PendingPickups PickupForBinding(Saves& state, std::string_view save_id) {
  // Each kind of room has its own evidence, so a pickup taken for one is never reported to the
  // other after the config changes. Version 2 shares a one-byte LegacyPickups mask with
  // older builds. Version 1 held one bool.
  const std::string_view kind = RigChecks(state) ? "rig" : "generated";
  const auto name = std::format("cvap.{}-pickup.binding.v2.{}", kind,
                                archipelago::CheckLog::UnboundFileName(save_id));
  auto* preview = gml::mod::CurrentHost().State<LegacyPickups>(name.c_str());
  if (preview == nullptr) preview = &state.local_pickups[name];
  if (kExtraPlacements == 0 || RigChecks(state)) return PendingPickups(*preview);

  // Additional placements have a separate block. Never shadow the five bits that
  // another DLL can change in the version 2 byte between loads.
  const auto extended = std::format("cvap.generated-pickup.binding.v3.{}",
                                    archipelago::CheckLog::UnboundFileName(save_id));
  auto* extra = gml::mod::CurrentHost().State<GroundSet>(extended.c_str());
  if (extra == nullptr) extra = &state.local_extra_pickups[extended];
  return {*preview, *extra, kExtraPlacements};
}

bool& GoalForBinding(Saves& state, std::string_view save_id) {
  const std::string_view kind = RigChecks(state) ? "rig" : "generated";
  const auto name = std::format("cvap.{}-goal.binding.v1.{}", kind,
                                archipelago::CheckLog::UnboundFileName(save_id));
  if (auto* pending = gml::mod::CurrentHost().State<bool>(name.c_str()); pending != nullptr) {
    return *pending;
  }
  return state.local_goals[name];
}

bool GoalReportable(const Saves& state) {
  // The pickup evidence's gates (HasUnreportedPickup): a report waits while the snapshot or the
  // log is blocked, and the victory stays in the host meanwhile.
  return state.binding_active && state.attached_goal != nullptr && *state.attached_goal &&
         !state.snapshot_blocked && !state.log_validation && !state.log_blocked;
}

bool OwnsPickup(const Saves& state) {
  return state.slot && state.attached_pickup && state.attached_pickup->Read() != 0;
}

// The pending placements the mod can resolve now: the Coin only once the bound room's slot data
// says whether it is a check there.
static GroundSet Resolvable(const Saves& state, GroundSet pending) {
  if (!state.extra_pickups) pending &= ~Bit(Ground::kCoin);
  return pending & ~state.reported_pickups;
}

bool HasUnreportedPickup(const Saves& state) {
  return state.binding_active && state.slot && state.attached_pickup && !state.snapshot_blocked &&
         Resolvable(state, state.attached_pickup->Read()) != 0 && !state.log_validation &&
         !state.log_blocked;
}

// What the player is told when a pickup is refused; no reason names the placement's contents.
constexpr std::u16string_view kSettingsUnknown =
    u"Archipelago: the room's settings aren't available yet. Connect to the room to take this "
    u"item.";
constexpr std::u16string_view kNotRecordable =
    u"Archipelago can't record this check right now. The item stays here.";
constexpr std::u16string_view kOtherRoom =
    u"Archipelago: this character belongs to another kind of room. The item stays here.";
// The popup showed the longest reason whole (research/pickups.md, "Notice runs"): none is longer.
static_assert(kOnlineMode.size() <= kSettingsUnknown.size());

// The award while no character is attached: vanilla only for a character whose save the load
// read and found without a binding (Load leaves it ineligible and unattached). An attempt alone
// proves nothing: a failed, delayed or blocked attachment, or one not tried Offline, is refused.
static cv::GroundAward UnattachedAward(const Saves& state) {
  const bool no_binding = state.attempted && !state.pickup_eligible && !state.attachment_delayed &&
                          !state.blocked_pickup && !state.awaiting_initial_snapshot &&
                          !NeedsTitleLoad(state);
  return no_binding ? cv::GroundAward::kVanilla : cv::GroundAward::kRefuse;
}

cv::GroundRule GroundRuleFor(const Saves& state, Ground placement) {
  const auto [level, actor] = GroundActorOf(placement);
  const auto rule = [&](cv::GroundAward award, std::u16string_view reason = {}) {
    return cv::GroundRule{.level = level, .actor = actor, .award = award, .reason = reason};
  };
  // Without the config there is no room to report to: play outside Archipelago.
  if (!state.connection) return rule(cv::GroundAward::kVanilla);
  if (!state.client || !state.slot || !state.attached_pickup) {
    return rule(UnattachedAward(state), state.online_load ? kOnlineMode : kNotRecordable);
  }
  if (!state.pickup_eligible) return rule(cv::GroundAward::kRefuse, kOtherRoom);
  if (!PickupLocation(state, placement)) return rule(cv::GroundAward::kVanilla);
  // Before consent: the item stays, nothing is withheld or logged (the room's settings are
  // unknown to an unbound character, so the Coin's reason is the same one).
  if (AwaitingConsent(state)) return rule(cv::GroundAward::kRefuse, kSettingsUnknown);
  if (placement == Ground::kCoin && !state.extra_pickups) {
    return rule(cv::GroundAward::kRefuse, kSettingsUnknown);
  }
  if (placement == Ground::kCoin && !*state.extra_pickups) return rule(cv::GroundAward::kVanilla);
  // Evidence kept while the log can't be read or a report waits would live only in memory.
  if (state.snapshot_blocked || state.log_blocked || state.log_validation || state.departing ||
      state.retry_grant_report || state.pending_report) {
    return rule(cv::GroundAward::kRefuse, kNotRecordable);
  }
  return rule(cv::GroundAward::kReplace);
}

std::optional<cv::GroundRule> ChestRuleFor(const Saves& state, Ground chest) {
  if (!state.connection) return std::nullopt;
  // Where the chest is no check, as in the rig, it is vanilla whatever the attachment is doing.
  if (!PickupLocation(state, chest)) {
    const auto [level, actor] = GroundActorOf(chest);
    return cv::GroundRule{
        .level = level, .actor = actor, .award = cv::GroundAward::kVanilla, .reason = {}};
  }
  return GroundRuleFor(state, chest);
}

bool AwaitingConsent(const Saves& state) {
  return state.client && state.slot && state.attached_pickup && state.pickup_eligible &&
         !state.binding_active;
}

// The attached character of the configured kind of room, whose evidence the host keeps by save.
static bool AttachedEligible(const Saves& state) {
  return state.client && state.slot && state.attached_pickup && state.pickup_eligible;
}

// The guard must keep the evidence before it skips the weapon. The later arena job can
// disappear on reload. Reporting still waits for HasUnreportedPickup and a quiet session.
// std-exception: performance -- check the slot here, once at the matching award, so a
// character switch cannot transfer a win. No server or disk access inside the guard.
static bool KeepOliverCheck(ue::GameThread game_thread) noexcept {
  bool kept = false;
  const bool ran = entry::Run("keeping Oliver's check", [&] {
    Saves& state = State();
    const std::scoped_lock lock(state.mutex);
    // A changed slot leaves the award vanilla. CheckBossAward reports the missed check once.
    if (!AttachedEligible(state) || !state.connection || !PickupLocation(state, Ground::kOliver) ||
        !RequireAttachedSlotForEvidence(game_thread, *state.slot)) {
      return;
    }
    state.attached_pickup->Add(Bit(Ground::kOliver));
    // The proven final win, kept with its check; the queued BossRewards job skips it.
    if (state.attached_goal != nullptr && IsGoal(BossRuleOf(Ground::kOliver).defeat_symbol)) {
      *state.attached_goal = true;
    }
    kept = true;
  });
  return ran && kept;
}

std::optional<cv::BossRule> BossRuleFor(const Saves& state) {
  if (!state.connection || !PickupLocation(state, Ground::kOliver)) return std::nullopt;
  if (!AttachedEligible(state)) return std::nullopt;
  auto rule = BossRuleOf(Ground::kOliver);
  rule.keep_check = &KeepOliverCheck;
  return rule;
}

// The attached save's Seal receipt, read from its binding at most once per change; empty while
// the client can't list the receipts under the save's N (an unverified or rolled-back list).
static std::optional<bool> SealReceived(Saves& state) {
  if (state.seal_received) return state.seal_received;
  const auto& binding = state.client->Binding();
  const auto items = state.client->ReceivedItems();
  if (std::cmp_less(items.size(), binding.applied_count)) return std::nullopt;
  state.seal_received = OliverSealReceived(binding, items);
  return state.seal_received;
}

OliverEntry OliverEntryOf(Saves& state) {
  // Without the config there is no room: play outside Archipelago.
  if (!state.connection) return OliverEntry::kOpen;
  if (!state.client || !state.slot || !state.attached_pickup) {
    return UnattachedAward(state) == cv::GroundAward::kVanilla ? OliverEntry::kOpen
                                                               : OliverEntry::kUnknown;
  }
  // A character of another kind of room than the configured one: its room isn't the one read.
  if (!state.pickup_eligible) return OliverEntry::kUnknown;
  // Before consent Oliver's fight would be a check no room has accepted.
  if (AwaitingConsent(state) && PickupLocation(state, Ground::kOliver)) {
    return OliverEntry::kUnknown;
  }
  if (RigChecks(state)) return OliverEntry::kOpen;  // the rig has no Seal
  if (state.oliver_seal == false) return OliverEntry::kOpen;
  const auto received = SealReceived(state);
  // The save's own Seal opens the gate whatever the setting, as offline before the room is read,
  // but not for a character whose room was refused as incompatible since its load.
  if (!state.oliver_seal) {
    return received == true && !state.connection_suppressed ? OliverEntry::kOpen
                                                            : OliverEntry::kUnknown;
  }
  if (!received) return OliverEntry::kUnknown;
  return *received ? OliverEntry::kOpen : OliverEntry::kSealMissing;
}

void PublishGroundRules(ue::GameThread game_thread, const Saves& state) {
  // generated.cc checks that the catalog's ground items and chests fill cv/'s tables.
  std::array<cv::GroundRule, cv::kMaxGroundRules> rules;
  const auto ground = GroundPlacements();
  std::ranges::transform(ground, rules.begin(),
                         [&](Ground placement) { return GroundRuleFor(state, placement); });
  cv::SetGroundRules(game_thread, std::span(rules).first(ground.size()));
  cv::ChestRules chests;
  std::ranges::transform(ChestPlacements(), chests.begin(),
                         [&](Ground chest) { return ChestRuleFor(state, chest); });
  cv::SetChestRules(game_thread, chests);
  cv::SetBossRule(game_thread, BossRuleFor(state));
}

// Keeps `placement`'s evidence for the character it is of, as GroundRuleFor's replacement
// expected.
[[nodiscard]] static Result<void> RecordPlacement(ue::GameThread game_thread, Saves& state,
                                                  Ground placement) {
  if (state.snapshot_blocked || !state.pickup_eligible || !state.connection) return {};
  if (!PickupLocation(state, placement)) return {};
  const auto bit = Bit(placement);
  if (NeedsTitleLoad(state)) {
    const auto& creation = *state.creation;
    if (creation.phase != CreationPhase::kPrepared) return {};
    return KeepPickupForCarrier(game_thread, state, creation.slot,
                                {creation.save_id.data(), creation.save_id.size()}, bit);
  }
  if (state.attached_pickup && state.slot) {
    // Refused ground and chest interactions leave the award in place. A delayed event from
    // another attachment cannot turn one into a check. Oliver's guard keeps its own evidence.
    if (!state.binding_active) return Fail("pickup evidence arrived before room confirmation");
    // The game gave the pickup already: a busy session holds its report, not its evidence.
    const auto field = RequireAttachedSlotForEvidence(game_thread, *state.slot);
    if (!field) return field;
    state.attached_pickup->Add(bit);
    return {};
  }
  if (state.new_game && state.created_slot && state.first_snapshot_id) {
    return KeepPickupForCarrier(game_thread, state, *state.created_slot, *state.first_snapshot_id,
                                bit);
  }
  if (state.blocked_pickup) {
    return KeepPickupForCarrier(game_thread, state, state.blocked_pickup->slot,
                                state.blocked_pickup->save_id, bit);
  }
  if (state.attempted && !state.attachment_delayed && !state.awaiting_initial_snapshot) return {};
  const auto offline = cv::IsOffline(game_thread);
  if (!offline) return std::unexpected(offline.error());
  if (!*offline) return {};
  const auto slot = cv::CharacterSlot(game_thread);
  if (!slot) {
    state.unresolved_pickups |= bit;
    return std::unexpected(slot.error());
  }
  if (!AdoptNewSlot(state, *slot)) return {};
  if (state.provisional_slot != *slot) state.provisional_pickups = 0;
  state.provisional_slot = *slot;
  state.provisional_pickups |= bit;
  if (std::exchange(state.attachment_delayed, false)) {
    state.attempted = false;
    state.retried_attachment = false;
  }
  return {};
}

Result<void> RecordPickup(ue::GameThread game_thread, Saves& state,
                          const cv::PickupEvidence& pickup) {
  const auto placement = GroundPickup(pickup);
  if (!placement) return {};
  return RecordPlacement(game_thread, state, *placement);
}

Result<void> RecordChest(ue::GameThread game_thread, Saves& state, const cv::ChestOpened& opened) {
  if (!opened.award_withheld) return {};
  const auto placement = OpenedChest(opened);
  if (!placement) {
    return Fail(
        std::format("the withheld award of {} left no persistent hold, so no check", opened.actor));
  }
  // An opening accepted under kReplace whose save became unrecordable before Opened.
  if (state.connection && PickupLocation(state, *placement) &&
      (state.snapshot_blocked || !state.pickup_eligible)) {
    return Fail(
        std::format("the withheld award of {} came while its check can't be recorded, so "
                    "no check",
                    opened.actor));
  }
  return RecordPlacement(game_thread, state, *placement);
}

Result<void> CheckBossAward(const Saves& state, const cv::BossRewards& rewards) {
  if (rewards.award_withheld) return {};
  const auto boss = BossOf(rewards.defeat_symbol);
  if (!boss || !state.connection || !PickupLocation(state, *boss)) return {};
  const bool unattached = !state.client || !state.slot || !state.attached_pickup;
  if ((unattached && UnattachedAward(state) == cv::GroundAward::kVanilla) ||
      (!unattached && !state.pickup_eligible)) {
    return {};
  }
  return Fail(
      std::format("{}'s reward call recorded no withheld award, so check {} is not recorded",
                  rewards.actor, GroundLocation(*boss)));
}

Result<void> RecordGoal(ue::GameThread game_thread, Saves& state, const cv::BossRewards& rewards) {
  if (rewards.award_withheld || !IsGoal(rewards.defeat_symbol) || !state.connection ||
      RigChecks(state)) {
    return {};
  }
  const bool unattached = !state.client || !state.slot || state.attached_goal == nullptr;
  if (unattached) {
    if (UnattachedAward(state) == cv::GroundAward::kVanilla) return {};
    return Fail(
        std::format("{} was defeated with no attached character, so the goal is not "
                    "recorded",
                    rewards.actor));
  }
  if (!state.pickup_eligible) return {};
  if (const auto field = RequireAttachedSlotForEvidence(game_thread, *state.slot); !field) {
    return Fail(std::format("{} was defeated, but the goal is not recorded: {}", rewards.actor,
                            field.error().message));
  }
  *state.attached_goal = true;
  return {};
}

// Gives the kept victory to the library. Goal() returns nothing, so the log says only that.
static void ReportGoal(Saves& state) {
  if (!GoalReportable(state) || !state.client) return;
  *state.attached_goal = false;
  state.client->Goal();
  gml::mod::CurrentHost().Info("Archipelago: goal reached; reported to the client library");
}

void ReportActiveGoal(ue::GameThread game_thread, Saves& state) {
  if (GoalReportable(state) && state.slot && RequireAttachedField(game_thread, *state.slot)) {
    ReportGoal(state);
  }
}

static void LogCheck(archipelago::CheckResult result, int64_t location) {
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
}

struct Reported {
  // The placements the library took, or that are no check in this room.
  GroundSet handled = 0;
  // A check whose grant report must be repeated before the next placement.
  std::optional<int64_t> retry;
};

// Reports the resolvable placements in catalog order.
static Reported ReportPickups(Saves& state, archipelago::Client& client) {
  if (!state.binding_active || !state.attached_pickup) return {};
  const auto pending = *state.attached_pickup;
  const auto placements = Resolvable(state, pending.Read());
  const auto binding = client.Binding();
  if (!binding.Bound() || !BoundRoomMatches(RigChecks(state), binding.seed, binding.slot)) {
    return {.handled = placements, .retry = std::nullopt};
  }

  Reported reported;
  for (const auto placement : ReportedPlacements()) {
    const auto bit = Bit(placement);
    if ((placements & bit) == 0) continue;
    if (placement == Ground::kCoin && !state.extra_pickups.value_or(false)) {
      // The bound room's slot data says the Coin is no check: its vanilla award is all there is.
      pending.Remove(bit);
      gml::mod::CurrentHost().Info("Archipelago: the locker Coin is not a check in this room");
      reported.handled |= bit;
      continue;
    }
    // The game's award was withheld (GroundRuleFor); the library offers an own-world item as a
    // Found item (archipelago/SPEC.md, "Own-world items at pickup").
    const auto location = PickupLocation(state, placement);
    if (!location) {
      // RecordPickup keeps no such evidence; nothing to report in this kind of room.
      reported.handled |= bit;
      continue;
    }
    const bool collected = client.Collected(*location);
    const auto result = client.Check(*location);
    LogCheck(result, *location);
    if (result == archipelago::CheckResult::kRetryGrantReport) {
      reported.retry = *location;
      return reported;
    }
    if (!collected) {
      // Only kSending could have reached the server before the next connection.
      if (result == archipelago::CheckResult::kSending) {
        state.awaiting_confirmation |= bit;
      } else if (result == archipelago::CheckResult::kSavedOffline ||
                 result == archipelago::CheckResult::kSavedUnbound) {
        state.awaiting_poll |= bit;
      }
    }
    reported.handled |= bit;
  }
  return reported;
}

void ReportActivePickup(Saves& state) {
  if (!state.client || !HasUnreportedPickup(state)) return;
  // Deliveries and saves wait until the same report is recorded; the grant is never repeated.
  const auto reported = ReportPickups(state, *state.client);
  // Check can accept an offline check in memory while the library cannot write its log.
  // Keep the evidence until a fresh client reads it from the bound slot's log.
  state.reported_pickups |= reported.handled;
  if (reported.retry) {
    if (!state.retry_grant_report) {
      gml::mod::CurrentHost().Error("Archipelago: check {} is logged; repeating its grant report",
                                    *reported.retry);
    }
    state.retry_grant_report = reported.retry;
    return;
  }
  state.retry_grant_report.reset();
}

void ReportDepartingPickup(Saves& state) {
  if (!state.log_blocked && state.attached_pickup) {
    // An unresolved Coin stays in the host's evidence for the character's next attachment.
    (void)ReportPickups(state, *state.client);
  }
}

void FinishDeparture(ue::GameThread game_thread, Saves& state) {
  // A busy session detaches without the report: the evidence and a pending goal stay in the
  // host, by character, for that character's next attachment.
  if (cv::RequireQuietSession(game_thread)) {
    ReportDepartingPickup(state);
    ReportGoal(state);
  }
  state.attached_pickup.reset();
  state.attached_goal = nullptr;
  state.departing = false;
  Detach(state, true);
}

ue::Step SendPickupOnGameThread(ue::GameThread game_thread) {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  state.pickup_queued = false;
  if (state.departing) {
    if (!state.log_validation) FinishDeparture(game_thread, state);
  } else if (cv::InField(game_thread) && cv::RequireQuietSession(game_thread)) {
    // Retried every tick while the evidence is unreported.
    ReportActivePickup(state);
    ReportActiveGoal(game_thread, state);
  }
  return ue::Step::kDone;
}

void RestoreOutbound(Saves& state, const archipelago::Client& client) {
  state.awaiting_poll = 0;
  state.awaiting_connection = 0;
  state.awaiting_confirmation = 0;
  state.outbound.clear();
  state.outbound_wait_ticks = 0;
  const auto checks = client.Checks();
  for (const auto placement : ReportedPlacements()) {
    const auto location = PickupLocation(state, placement);
    if (!location) continue;
    const auto check = std::ranges::find(checks, *location, &archipelago::CheckInfo::location);
    if (check != checks.end() && !check->confirmed) state.awaiting_connection |= Bit(placement);
  }
}

void ArmPendingChecks(Saves& state, const ev::Connected& connected) {
  if (state.awaiting_connection == 0 || !state.slot_compatible) return;
  const auto binding = state.client->Binding();
  if (!binding.Bound() || binding.seed != connected.seed || binding.slot != connected.slot) return;

  // A check logged offline can be collected remotely before its first send. After restart
  // that also looks like a lost acknowledgment. Only arm a check still missing on connection.
  for (const auto placement : ReportedPlacements()) {
    if ((state.awaiting_connection & Bit(placement)) == 0) continue;
    const auto location = PickupLocation(state, placement);
    if (location && std::ranges::contains(connected.missing_locations, *location)) {
      state.awaiting_confirmation |= Bit(placement);
    }
  }
  state.awaiting_connection = 0;
}

void ConfirmOutbound(Saves& state, int64_t location) {
  for (const auto placement : ReportedPlacements()) {
    const auto bit = Bit(placement);
    if ((state.awaiting_confirmation & bit) == 0 || PickupLocation(state, placement) != location) {
      continue;
    }
    // Deferred confirmations have no seed and can outlive UnloadSave in the pinned client.
    // Only the current attachment's log can corroborate this event (research/pickup-ui.md).
    const auto checks = state.client->Checks();
    const auto check = std::ranges::find(checks, location, &archipelago::CheckInfo::location);
    if (check == checks.end() || !check->confirmed) return;
    state.awaiting_confirmation &= ~bit;
    state.outbound.push_back(placement);
    state.outbound_wait_ticks = 0;
    return;
  }
}

void ShowOutbound(ue::GameThread game_thread, Saves& state) {
  if (state.outbound.empty() || !state.slot || !state.slot_compatible) return;
  // Space retries like the collected trigger poll while waiting for the HUD or names.
  constexpr uint32_t kRetryTicks = 30;
  if (state.outbound_wait_ticks != 0) {
    --state.outbound_wait_ticks;
    return;
  }
  state.outbound_wait_ticks = kRetryTicks;
  if (!RequireAttachedField(game_thread, *state.slot) || !cv::GrantReady(game_thread)) return;

  // A scout without a name must not block other ready sends. Look up the
  // current binding again instead of carrying display text across connections.
  for (auto it = state.outbound.begin(); it != state.outbound.end();) {
    const auto location = PickupLocation(state, *it);
    if (!location) {
      it = state.outbound.erase(it);
      continue;
    }
    const auto contents = state.client->Lookup(*location);
    if (contents && contents->own_world) {
      it = state.outbound.erase(it);
      continue;
    }
    const auto row = SelectOutboundRow(contents);
    if (!row) {
      ++it;
      continue;
    }
    state.outbound.erase(it);
    state.outbound_wait_ticks = 0;
    const auto shown = ShowOutboundPickup(game_thread, *row);
    if (!shown) {
      gml::mod::CurrentHost().Error("Archipelago: the notice for check {} failed: {}", *location,
                                    shown.error().message);
    }
    return;
  }
}

void ReconcilePickup(Saves& state, const archipelago::Client& client, bool bound) {
  if (!state.attached_pickup) return;
  state.reported_pickups = 0;
  for (const auto placement : ReportedPlacements()) {
    const auto location = PickupLocation(state, placement);
    if (location && client.Collected(*location)) state.reported_pickups |= Bit(placement);
  }
  // An unbound check still needs the recovery copy while it is merged into the slot log.
  if (bound) {
    state.attached_pickup->Remove(state.reported_pickups);
  } else {
    state.attached_pickup->Add(state.reported_pickups);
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
