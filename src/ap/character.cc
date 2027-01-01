// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "gml/archipelago/check_log.h"
#include "gml/archipelago/client.h"
#include "gml/archipelago/items.h"
#include "gml/mod.h"

#include "ap/generated.h"
#include "ap/new_game.h"
#include "ap/runtime.h"
#include "ap/save_binding.h"
#include "base/entry.h"
#include "base/error.h"
#include "base/scope_exit.h"
#include "cv/flow.h"
#include "cv/save.h"
#include "cv/save_record.h"
#include "ue/game_thread.h"

namespace cvap::ap {
namespace runtime {

static bool* VerifiedSnapshot(std::string_view save_id) {
  const auto name = "cvap.verified-snapshot.v1." + archipelago::CheckLog::UnboundFileName(save_id);
  return gml::mod::CurrentHost().State<bool>(name.c_str());
}

bool NeedsTitleLoad(const Saves& state) {
  return !state.new_game && state.creation != nullptr &&
         state.creation->phase != CreationPhase::kNone;
}

// The native slot the game has active is the attached character's.
[[nodiscard]] static Result<void> RequireSlot(ue::GameThread game_thread, int32_t slot) {
  const auto active = cv::CharacterSlot(game_thread);
  if (!active) return std::unexpected(active.error());
  if (*active != slot) return Fail("the active character slot changed");
  return {};
}

Result<void> RequireAttachedSlotForEvidence(ue::GameThread game_thread, int32_t slot) {
  if (const auto field = cv::RequireOfflineFieldForEvidence(game_thread); !field) return field;
  return RequireSlot(game_thread, slot);
}

Result<void> RequireAttachedField(ue::GameThread game_thread, int32_t slot) {
  if (const auto field = cv::RequireOfflineField(game_thread); !field) return field;
  return RequireSlot(game_thread, slot);
}

static bool RetainedInitialIdentity(const Saves& state) {
  return state.creation != nullptr && state.creation->save_id.front() != '\0' &&
         !state.initial_binding && !state.first_snapshot_id;
}

static bool AdoptSlot(Saves& state, int32_t slot) {
  if (!state.new_game) return true;
  if (RetainedInitialIdentity(state) && state.creation->slot != slot) return false;
  if (state.created_slot == slot) return true;
  if (state.first_snapshot_id || state.initial_binding) return false;
  // A newly created character can occupy an earlier character's native slot.
  state.initial_binding.reset();
  state.first_snapshot_id.reset();
  state.first_save_attempt = 0;
  state.first_save_started = false;
  state.blocked_pickup.reset();
  state.provisional_slot.reset();
  state.provisional_pickups = 0;
  state.created_slot = slot;
  if (state.creation != nullptr && state.creation->phase != CreationPhase::kNone &&
      state.creation->slot != slot) {
    *state.creation = {.phase = CreationPhase::kAwaitingPreparation};
  }
  return true;
}

bool AdoptNewSlot(Saves& state, int32_t slot) {
  const auto unresolved = std::exchange(state.unresolved_pickups, GroundSet{});
  if (!AdoptSlot(state, slot)) return false;
  if (unresolved == 0) return true;
  if (state.provisional_slot != slot) state.provisional_pickups = 0;
  state.provisional_slot = slot;
  state.provisional_pickups |= unresolved;
  return true;
}

[[nodiscard]] static Result<cv::SaveRecord> InitialRecord(int32_t slot, std::string_view save_id) {
  archipelago::SaveBinding binding;
  binding.save_id = save_id;
  return cv::EncodeSaveRecord(slot, binding.Encode());
}

static bool MatchesInterruptedWrite(const cv::SaveRecord& record, const cv::SaveRecord& expected) {
  return cv::IsInvalidatedSaveRecord(record) && std::ranges::all_of(record, [&](const auto& entry) {
           if (entry.first == cv::kSaveRecordLength) return true;
           // The table may retain zeroed keys from before creation.
           const auto value = expected.find(entry.first);
           return entry.second == 0 || (value != expected.end() && entry.second == value->second);
         });
}

static bool MatchesCompleteInitial(const cv::SaveRecord& record, const cv::SaveRecord& expected) {
  // A previous carrier may have left additional zeroed keys in the game's table.
  return std::ranges::all_of(expected,
                             [&](const auto& entry) {
                               const auto actual = record.find(entry.first);
                               return actual != record.end() && *actual == entry;
                             }) &&
         std::ranges::all_of(record, [&](const auto& entry) {
           return entry.second == 0 || expected.contains(entry.first);
         });
}

static CreationPhase FailedInitialWritePhase(ue::GameThread game_thread, int32_t slot,
                                             std::string_view save_id, CreationPhase previous) {
  const auto expected = InitialRecord(slot, save_id);
  const auto record = cv::ReadSaveRecord(game_thread);
  if (record && expected && MatchesInterruptedWrite(*record, *expected)) {
    return CreationPhase::kWriteInterrupted;
  }
  if (previous == CreationPhase::kPrepared || previous == CreationPhase::kWriteInterrupted ||
      (record && expected && MatchesCompleteInitial(*record, *expected))) {
    return CreationPhase::kReadbackPending;
  }
  return previous;
}

static bool ReadbackPending(const Saves& state) {
  return state.creation != nullptr && state.creation->phase == CreationPhase::kReadbackPending;
}

[[nodiscard]] static Result<void> RequireOfflineRetry(ue::GameThread game_thread) {
  const auto offline = cv::IsOffline(game_thread);
  if (!offline) return std::unexpected(offline.error());
  if (!*offline) return Fail("character binding retry requires Offline mode");
  return {};
}

[[nodiscard]] static Result<void> Store(ue::GameThread game_thread, Saves& state, int32_t slot,
                                        const archipelago::SaveBinding& binding) {
  state.preparing = true;
  const ScopeExit done([&] { state.preparing = false; });
  const auto record = cv::EncodeSaveRecord(slot, binding.Encode());
  if (!record) return std::unexpected(record.error());
  return cv::WriteSaveRecord(game_thread, *record);
}

[[nodiscard]] static Result<void> StoreInitialBinding(ue::GameThread game_thread, Saves& state,
                                                      int32_t slot) {
  if (!state.initial_binding) {
    if (state.first_snapshot_id) {
      state.initial_binding.emplace();
      state.initial_binding->save_id = *state.first_snapshot_id;
    } else if (state.creation != nullptr && state.creation->slot == slot &&
               state.creation->phase == CreationPhase::kAwaitingPreparation &&
               state.creation->save_id.front() != '\0') {
      state.initial_binding.emplace();
      state.initial_binding->save_id.assign(state.creation->save_id.begin(),
                                            state.creation->save_id.end());
    } else {
      state.initial_binding = archipelago::SaveBinding::Create();
    }
  }
  const auto& binding = *state.initial_binding;
  const auto written = Store(game_thread, state, slot, binding);
  if (state.creation != nullptr && binding.save_id.size() == state.creation->save_id.size()) {
    state.creation->slot = slot;
    state.creation->phase = written ? CreationPhase::kPrepared
                                    : FailedInitialWritePhase(game_thread, slot, binding.save_id,
                                                              state.creation->phase);
    std::ranges::copy(binding.save_id, state.creation->save_id.begin());
  }
  if (!written) {
    state.first_save_attempt = 0;
    state.first_save_started = false;
    return std::unexpected(written.error());
  }

  state.first_snapshot_id = binding.save_id;
  const auto pending = PickupForBinding(state, binding.save_id);
  GroundSet taken = std::exchange(state.unresolved_pickups, GroundSet{});
  if (state.provisional_slot == slot) taken |= state.provisional_pickups;
  pending.Add(taken);
  state.provisional_slot.reset();
  state.provisional_pickups = 0;
  state.blocked_pickup = PickupIdentity{.slot = slot, .save_id = binding.save_id};
  state.awaiting_initial_snapshot = false;
  state.initial_binding.reset();
  state.attempted = false;
  gml::mod::CurrentHost().Info("character binding: first snapshot slot {}", slot);
  return {};
}

[[nodiscard]] static Result<void> PreparedCarrier(int32_t slot, std::string_view save_id,
                                                  const cv::SaveRecord& record) {
  const auto encoded = cv::DecodeSaveRecord(slot, record);
  if (!encoded) return std::unexpected(encoded.error());
  if (!*encoded) return Fail("character save blocked without the prepared carrier");
  const auto binding = archipelago::SaveBinding::Decode(**encoded);
  if (!binding || binding->save_id != save_id) {
    return Fail("character save blocked because the carrier belongs to another character");
  }
  return {};
}

Result<void> KeepPickupForCarrier(ue::GameThread game_thread, Saves& state, int32_t prepared_slot,
                                  std::string_view save_id, GroundSet placements) {
  const auto field = cv::InFieldNow(game_thread);
  if (!field) return std::unexpected(field.error());
  if (!*field) return {};
  const auto offline = cv::IsOffline(game_thread);
  if (!offline) return std::unexpected(offline.error());
  if (!*offline) return {};

  const auto slot = cv::CharacterSlot(game_thread);
  if (!slot) return std::unexpected(slot.error());
  if (*slot != prepared_slot) return {};
  const auto record = cv::ReadSaveRecord(game_thread);
  if (!record) return std::unexpected(record.error());
  // Keep session evidence by character while attachment verifies the carrier.
  if (PreparedCarrier(*slot, save_id, *record)) {
    const auto pending = PickupForBinding(state, save_id);
    pending.Add(placements);
  }
  return {};
}

[[nodiscard]] static Result<void> ExistingCarrier(ue::GameThread game_thread, Saves& state,
                                                  int32_t slot, const cv::SaveRecord& record) {
  if (state.created_slot != slot) return Fail("character save requested for a different slot");
  if (state.initial_binding) {
    const auto expected = InitialRecord(slot, state.initial_binding->save_id);
    if (!expected) return std::unexpected(expected.error());
    if (!MatchesCompleteInitial(record, *expected)) {
      return Fail("character save blocked because the initial carrier does not match");
    }
    return StoreInitialBinding(game_thread, state, slot);
  }
  if (state.first_snapshot_id) return PreparedCarrier(slot, *state.first_snapshot_id, record);
  return Fail("character save blocked before the new binding is prepared");
}

[[nodiscard]] static Result<void> RetryInterruptedSave(ue::GameThread game_thread, Saves& state,
                                                       cv::SaveRequest request,
                                                       const cv::SaveRecord& record) {
  auto& creation = *state.creation;
  if (creation.save_id.front() == '\0') {
    return Fail("return to the title and load the saved character before saving its binding");
  }
  const bool interrupted_write =
      creation.phase == CreationPhase::kWriteInterrupted && cv::IsInvalidatedSaveRecord(record);
  const bool incomplete = creation.phase != CreationPhase::kPrepared;
  const auto active = incomplete && request.slot >= 0 ? Result<int32_t>{request.slot}
                                                      : cv::CharacterSlot(game_thread);
  if (!active) return std::unexpected(active.error());
  if (*active != creation.slot || (request.slot >= 0 && request.slot != *active)) {
    return Fail("character save retry requested for a different slot");
  }
  const std::string_view save_id{creation.save_id.data(), creation.save_id.size()};
  // The retained identity authorizes the native retry. Attachment still needs a title load.
  const auto offline = RequireOfflineRetry(game_thread);
  if (!offline) return std::unexpected(offline.error());
  if (creation.phase == CreationPhase::kPrepared) return PreparedCarrier(*active, save_id, record);
  const auto expected = InitialRecord(*active, save_id);
  if (!expected) return std::unexpected(expected.error());
  if (!MatchesCompleteInitial(record, *expected)) {
    if (!interrupted_write || !MatchesInterruptedWrite(record, *expected)) {
      return Fail("character save blocked because the initial carrier does not match");
    }
    state.preparing = true;
    const ScopeExit done([&] { state.preparing = false; });
    const auto written = cv::WriteSaveRecord(game_thread, *expected);
    if (!written) {
      creation.phase = FailedInitialWritePhase(game_thread, *active, save_id, creation.phase);
      return std::unexpected(written.error());
    }
  }
  creation.phase = CreationPhase::kPrepared;
  state.new_game = false;
  return {};
}

[[nodiscard]] static Result<void> ValidateInitialRetry(const Saves& state,
                                                       const cv::SaveRecord& record) {
  if (!state.new_game || !state.initial_binding || !state.created_slot) {
    return Fail("character save blocked while the binding record is invalidated");
  }
  if (ReadbackPending(state)) {
    return Fail("character save retry requires the complete initial carrier");
  }
  const auto expected = InitialRecord(*state.created_slot, state.initial_binding->save_id);
  if (!expected) return std::unexpected(expected.error());
  if (!MatchesInterruptedWrite(record, *expected)) {
    return Fail("character save blocked by a different invalidated carrier");
  }
  return {};
}

[[nodiscard]] static Result<int32_t> RequestedSlot(ue::GameThread game_thread, const Saves& state,
                                                   int32_t requested, bool has_record,
                                                   bool invalidated) {
  const bool incomplete =
      invalidated || (has_record && state.initial_binding && !state.first_snapshot_id);
  if (incomplete && requested >= 0) {
    // A rejected first save never ran the native writer that switches the active slot.
    if (state.created_slot != requested) {
      return Fail("character save retry requested for a different slot");
    }
    return requested;
  }
  if (requested >= 0 && !has_record) return requested;
  const auto active = cv::CharacterSlot(game_thread);
  if (!active) return std::unexpected(active.error());
  if (requested >= 0 && requested != *active) {
    return Fail("character save requested for a different slot");
  }
  if (invalidated && state.created_slot != *active) {
    return Fail("character save retry requested for a different slot");
  }
  return *active;
}

enum class InitialCapture : uint8_t { kUntracked, kPrepared };

[[nodiscard]] static Result<InitialCapture> BeforeAttachment(ue::GameThread game_thread,
                                                             Saves& state,
                                                             cv::SaveRequest request) {
  const auto record = cv::ReadSaveRecord(game_thread);
  if (!record) return std::unexpected(record.error());
  const bool empty = cv::IsEmptySaveRecord(*record);
  if (empty && ReadbackPending(state)) {
    return Fail("character save retry requires the complete initial carrier");
  }
  if (!empty && (NeedsTitleLoad(state) || RetainedInitialIdentity(state))) {
    return RetryInterruptedSave(game_thread, state, request, *record).transform([] {
      return InitialCapture::kUntracked;
    });
  }
  const bool invalidated = cv::IsInvalidatedSaveRecord(*record);
  if (invalidated) {
    const auto retry = ValidateInitialRetry(state, *record);
    if (!retry) return std::unexpected(retry.error());
  }
  if (request.slot < 0 && !state.new_game) return InitialCapture::kUntracked;

  // An installed guard can see the previous generation's live record before the load job
  // runs. A native explicit slot change would otherwise copy that record to the wrong file.
  const bool has_record = !invalidated && !record->empty() && (!state.new_game || !empty);
  if (!has_record && !state.new_game) return InitialCapture::kUntracked;
  const auto slot = RequestedSlot(game_thread, state, request.slot, has_record, invalidated);
  if (!slot) return std::unexpected(slot.error());
  if (!state.new_game) return InitialCapture::kUntracked;
  if (has_record) {
    const auto offline = RequireOfflineRetry(game_thread);
    if (!offline) return std::unexpected(offline.error());
    return ExistingCarrier(game_thread, state, *slot, *record).transform([] {
      return InitialCapture::kPrepared;
    });
  }
  if (!AdoptNewSlot(state, *slot)) {
    return Fail("character save requested for a different slot");
  }

  const auto offline = cv::IsOffline(game_thread);
  if (!offline) return std::unexpected(offline.error());
  if (!*offline) {
    if (invalidated || state.first_snapshot_id || state.initial_binding) {
      return Fail("character binding retry requires Offline mode");
    }
    return InitialCapture::kUntracked;
  }
  return StoreInitialBinding(game_thread, state, *slot).transform([] {
    return InitialCapture::kPrepared;
  });
}

[[nodiscard]] static std::unexpected<Error> RetryAttachment(Saves& state, Error error) {
  state.attempted = std::exchange(state.retried_attachment, true);
  state.attachment_delayed = state.attempted;
  state.next_attachment = std::chrono::steady_clock::now() + std::chrono::seconds(1);
  return std::unexpected(std::move(error));
}

void ResumeAttachment(Saves& state, std::chrono::steady_clock::time_point now) {
  if (state.attachment_delayed && now >= state.next_attachment) {
    state.attempted = false;
  }
}

[[nodiscard]] static Result<std::optional<archipelago::SaveBinding>> ReadBinding(
    ue::GameThread game_thread, Saves& state, int32_t slot) {
  const auto record = cv::ReadSaveRecord(game_thread);
  if (!record) return RetryAttachment(state, record.error());
  const auto decoded = cv::DecodeSaveRecord(slot, *record);
  if (!decoded) {
    // An invalidated record is a write in progress or interrupted, not damage.
    if (!cv::IsInvalidatedSaveRecord(*record)) state.load_notice = LoadNotice::kUnreadable;
    state.provisional_slot.reset();
    state.provisional_pickups = 0;
    state.blocked_pickup.reset();
    return std::unexpected(decoded.error());
  }
  if (!*decoded) return std::nullopt;

  auto binding = archipelago::SaveBinding::Decode(**decoded);
  if (!binding || binding->save_id.empty()) {
    state.load_notice = LoadNotice::kUnreadable;
    state.provisional_slot.reset();
    state.provisional_pickups = 0;
    state.blocked_pickup.reset();
    return Fail("invalid or unsupported Archipelago binding");
  }
  return binding;
}

[[nodiscard]] static Result<void> AttachCharacter(Saves& state,
                                                  const archipelago::SaveBinding& binding,
                                                  int32_t slot) {
  const auto attached = Attach(state, *state.client, binding, state.consent);
  if (!attached) {
    state.blocked_pickup = PickupIdentity{.slot = slot, .save_id = binding.save_id};
    return RetryAttachment(state, attached.error());
  }
  state.blocked_pickup.reset();
  return {};
}

static bool SnapshotReady(const Saves& state, int32_t slot, std::string_view save_id) {
  auto* verified = VerifiedSnapshot(save_id);
  const bool first_save = state.new_game_saved && state.first_save_started &&
                          state.created_slot == slot && state.first_snapshot_id == save_id;
  if (state.loaded_from_title || first_save) {
    if (first_save) {
      gml::mod::CurrentHost().Info("character binding: verified first save slot {}", slot);
      if (state.creation != nullptr) *state.creation = {};
    }
    if (verified != nullptr) *verified = true;
    return true;
  }
  if (!state.new_game && verified != nullptr && *verified) return true;
  gml::mod::CurrentHost().Info(
      "Archipelago: return to the title and load the saved character to start its connection");
  return false;
}

[[nodiscard]] static Result<void> Load(ue::GameThread game_thread, Saves& state, int32_t slot) {
  if (NeedsTitleLoad(state)) {
    return Fail(
        "character creation was interrupted. Return to the title and load the saved character");
  }
  if (!AdoptNewSlot(state, slot)) {
    return RetryAttachment(state, Error{.message = "waiting for the prepared character slot"});
  }
  if (state.initial_binding && state.created_slot == slot) {
    state.awaiting_initial_snapshot = true;
    return {};
  }

  const auto existing = ReadBinding(game_thread, state, slot);
  if (!existing) return std::unexpected(existing.error());
  state.awaiting_initial_snapshot = state.new_game && !*existing;
  if (!*existing) {
    if (state.awaiting_initial_snapshot) return {};
    state.provisional_slot.reset();
    state.provisional_pickups = 0;
    state.pickup_eligible = false;
    state.load_notice = LoadNotice::kNoRecord;
    return Fail(
        "character has no Archipelago binding. Create a new Offline character with the mod active");
  }

  const auto& binding = **existing;
  if (state.new_game &&
      (state.created_slot != slot || state.first_snapshot_id != binding.save_id)) {
    // A carrier from before creation cannot take ownership of the new character's pickups.
    state.awaiting_initial_snapshot = !state.first_snapshot_id;
    return {};
  }
  const auto pending = PickupForBinding(state, binding.save_id);
  state.pickup_eligible =
      !binding.Bound() || BoundRoomMatches(RigChecks(state), binding.seed, binding.slot);
  const bool provisional = std::exchange(state.provisional_slot, std::nullopt) == slot;
  const auto evidence = std::exchange(state.provisional_pickups, GroundSet{});
  if (!state.pickup_eligible) {
    pending.Store(0);
  } else if (provisional) {
    pending.Add(evidence);
  }

  if (!SnapshotReady(state, slot, binding.save_id)) {
    state.blocked_pickup = PickupIdentity{.slot = slot, .save_id = binding.save_id};
    return {};
  }

  const bool first_attachment = std::exchange(state.first_attachment, false);
  const auto attached = AttachCharacter(state, binding, slot);
  if (!attached) return attached;
  state.slot = slot;
  state.attached_pickup = pending;
  bool& goal = GoalForBinding(state, binding.save_id);
  goal = goal && state.pickup_eligible;
  state.attached_goal = &goal;
  state.attachment_error.reset();
  if (!state.pickup_eligible) state.load_notice = LoadNotice::kOtherKind;
  if (state.pickup_eligible && (first_attachment || !binding.Bound())) {
    ReconcilePickup(state, *state.client, binding.Bound());
  }

  gml::mod::CurrentHost().Info("character binding: restored slot {} ({} bytes)", slot,
                               binding.Encode().size());
  ConnectAttached(state);
  return {};
}

[[nodiscard]] static Result<void> LoadInField(ue::GameThread game_thread, Saves& state) {
  state.attempted = true;
  state.attachment_delayed = false;
  state.online_load = false;
  const auto offline = cv::IsOffline(game_thread);
  if (!offline) {
    if (state.new_game_saved && state.first_save_started) {
      return RetryAttachment(state, offline.error());
    }
    return std::unexpected(offline.error());
  }
  state.online_load = !*offline;
  if (state.online_load && !state.new_game) {
    // Told only with a room configured: a save played without archipelago.cfg isn't
    // Archipelago's. Boss rewards can't be refused, so an Online win gives no check.
    if (!state.connection) return {};
    gml::mod::CurrentHost().Info(
        "Archipelago: the game is in Online mode, so this character isn't connected. Its items "
        "and checks are refused, and a boss fight gives the vanilla reward and no check. Quit to "
        "the title and choose Offline");
    return {};
  }
  const auto slot = cv::CharacterSlot(game_thread);
  if (!slot) return RetryAttachment(state, slot.error());
  if (!*offline) return {};
  if (!state.client) {
    state.client = std::make_unique<archipelago::Client>(*state.client_config);
    state.consent = NewGameConsent(ConsentMode(state));
    state.bind_request.reset();
    state.room_regen.reset();
    state.room_compatible.reset();
    state.room_extra_pickups.reset();
    state.room_oliver_seal.reset();
    state.room_partner.reset();
    state.failed_unbound_log.clear();
    state.first_attachment = true;
  }
  return Load(game_thread, state, *slot);
}

ue::Step LoadOnGameThread(ue::GameThread game_thread) {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  state.loading_queued = false;
  if (state.client_config && !state.attempted && !state.departing && !state.snapshot_blocked) {
    entry::Run("loading character binding", [&]() -> Result<void> {
      const auto field = cv::InFieldNow(game_thread);
      if (!field) return std::unexpected(field.error());
      if (!*field) return {};
      const auto loaded = LoadInField(game_thread, state);
      if (!loaded) {
        if (state.attachment_delayed && state.attachment_error == loaded.error()) return {};
        state.attachment_error = loaded.error();
      }
      return loaded;
    });
  }
  return ue::Step::kDone;
}

}  // namespace runtime

using runtime::Saves;
using runtime::State;

static uint64_t PrepareSaveAttempt(Saves& state, int32_t slot) {
  if (!state.new_game || state.new_game_saved || !state.first_snapshot_id || !state.created_slot) {
    return 0;
  }
  state.first_save_attempt = ++state.save_attempt_sequence;
  return slot < 0 || *state.created_slot == slot ? state.first_save_attempt : 0;
}

Result<cv::SavePreparation> BeforeSave(ue::GameThread game_thread, cv::SaveRequest request) {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  if (!state.client_config || !cv::SaveHooksInstalled(game_thread)) return cv::SavePreparation{};
  if (state.snapshot_blocked && !state.applying) {
    return Fail("character save blocked after a binding failure");
  }
  if (state.preparing) return cv::SavePreparation{.run = false};
  if (state.retry_grant_report && !state.applying) {
    return Fail("character save blocked until the game's grant is reported");
  }
  if (!state.slot) {
    const auto capture = runtime::BeforeAttachment(game_thread, state, request);
    if (!capture) return std::unexpected(capture.error());
    const bool observe = *capture == runtime::InitialCapture::kPrepared && request.async;
    return cv::SavePreparation{.attempt = observe ? PrepareSaveAttempt(state, request.slot) : 0};
  }
  if (!state.client) return Fail("character save blocked while the binding is unavailable");
  const auto active_slot = cv::CharacterSlot(game_thread);
  if (!active_slot) return std::unexpected(active_slot.error());
  if (*state.slot != *active_slot || (request.slot >= 0 && request.slot != *active_slot)) {
    return Fail("character save requested for a different slot");
  }
  request.slot = *active_slot;

  if (state.applying) {
    // If both flavors were requested in the same operation, a synchronous save satisfies both.
    if (!state.deferred || !request.async) state.deferred = request;
    return cv::SavePreparation{.run = false};
  }

  const auto written = runtime::Store(game_thread, state, request.slot, state.client->Binding());
  if (!written) return std::unexpected(written.error());
  gml::mod::CurrentHost().Info("character binding: snapshot slot {}", request.slot);
  return cv::SavePreparation{};
}

namespace runtime {

// The callback may run game code. Anything it changed about the attachment refuses the store,
// so the record is never written through the old identity.
[[nodiscard]] static Result<void> RequireSameAttachment(ue::GameThread game_thread,
                                                        const Saves& state,
                                                        const archipelago::Client* client,
                                                        int32_t slot, std::string_view save_id) {
  if (state.client.get() != client || state.slot != slot || client->Binding().save_id != save_id) {
    return Fail("the character attachment changed during the binding operation");
  }
  return RequireAttachedField(game_thread, slot);
}

Result<void> ApplyWithBinding(ue::GameThread game_thread, Saves& state, std::size_t max_growth,
                              const std::function<Result<void>(archipelago::Client&)>& apply) {
  // Only the repeat of a pending report may run while its failure blocks the snapshot.
  const bool repeating = state.pending_report.has_value();
  if (!state.client || !state.slot || !cv::InField(game_thread) ||
      (state.snapshot_blocked && !repeating) || state.applying || state.preparing) {
    return Fail("no active character binding for the operation");
  }

  const std::size_t current_size = state.client->Binding().Encode().size();
  if (current_size > cv::kSaveRecordLimit || max_growth > cv::kSaveRecordLimit - current_size) {
    return Fail("the operation would exceed character binding capacity");
  }
  const int32_t slot = *state.slot;
  const auto field = RequireAttachedField(game_thread, slot);
  if (!field) return field;
  const archipelago::Client* client = state.client.get();
  const std::string save_id = client->Binding().save_id;
  {
    state.applying = true;
    state.snapshot_blocked = true;
    const ScopeExit done([&] { state.applying = false; });
    const auto invalidated = cv::InvalidateSaveRecord(game_thread);
    if (!invalidated) return invalidated;
    const Result<void> applied = apply(*state.client);
    if (!applied) return applied;
    const auto same = RequireSameAttachment(game_thread, state, client, slot, save_id);
    if (!same) {
      // A save deferred for the old character must not run for another one.
      state.deferred.reset();
      return same;
    }

    // Keep the live table current during the interval when the development host replaces
    // the DLL and its hooks. The file still changes only through a native save.
    const auto written = Store(game_thread, state, slot, state.client->Binding());
    if (!written) return written;
    state.snapshot_blocked = false;
  }
  const auto request = std::exchange(state.deferred, std::nullopt);
  if (!request) return {};
  const auto replayed = cv::RequestCharacterSave(game_thread, *request);
  if (!replayed) return std::unexpected(replayed.error());
  if (!*replayed) return Fail("the character save was deferred again");
  return {};
}

}  // namespace runtime

Result<void> WithBinding(ue::GameThread game_thread, std::size_t max_growth,
                         const std::function<Result<void>(gml::archipelago::Client&)>& apply) {
  game_thread.Check();
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  if (state.pending_report || state.retry_grant_report) {
    return Fail("waiting to repeat an Archipelago report");
  }
  return runtime::ApplyWithBinding(game_thread, state, max_growth, apply);
}

}  // namespace cvap::ap
