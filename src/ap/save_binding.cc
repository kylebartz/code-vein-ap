// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/save_binding.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "gml/archipelago/check_log.h"
#include "gml/archipelago/client.h"
#include "gml/archipelago/items.h"
#include "gml/archipelago/session.h"
#include "gml/mod.h"

#include "ap/config.h"
#include "ap/rig.h"
#include "base/entry.h"
#include "base/error.h"
#include "base/win32.h"
#include "cv/events.h"
#include "cv/flow.h"
#include "cv/save.h"
#include "cv/save_record.h"
#include "ue/game_thread.h"

namespace cvap::ap {

enum class Confirmation : uint8_t { kExpired, kIncomplete, kBound };

// The named callable keeps the release DLL independent of the build directory.
struct ConfirmProposal {
  uint64_t id;
  std::reference_wrapper<Confirmation> confirmation;

  [[nodiscard]] Result<void> operator()(gml::archipelago::Client& client) const {
    // A superseded proposal is harmless. A later event carries the new proposal.
    if (client.AnswerBind(id, gml::archipelago::BindDecision::kConfirm)) {
      confirmation.get() =
          client.Binding().Bound() ? Confirmation::kBound : Confirmation::kIncomplete;
    }
    return {};
  }
};

namespace {

namespace archipelago = gml::archipelago;
namespace ev = archipelago::event;
namespace fs = std::filesystem;

constexpr std::string_view kIncompleteBinding =
    "Archipelago: could not complete binding. Reload the character to replay checks";
constexpr std::size_t kEventsPerStep = 16;

enum class BindingDiagnostic : uint8_t { kDefault, kHandled, kFollowUp, kLoadFailed };

struct RetiredEvents {
  std::vector<archipelago::Event> events;
  std::size_t reported;
  BindingDiagnostic diagnostic;
};

struct LogValidation {
  std::vector<archipelago::Event> events;
  std::string save_id;
};

struct Saves {
  // Protects the client and reload state against shutdown during a save hook. A nested
  // save request on the game thread enters recursively and is rejected during preparation.
  std::recursive_mutex mutex;
  std::unique_ptr<archipelago::Client> client;
  std::optional<archipelago::Config> client_config;
  std::optional<archipelago::SaveBinding> initial_binding;
  std::optional<Connection> connection;
  std::optional<LogValidation> log_validation;
  std::string failed_unbound_log;
  std::map<std::string, bool> local_pickups;
  bool* attached_pickup = nullptr;
  bool* blocked_pickup = nullptr;
  std::vector<archipelago::Event> events;
  std::list<RetiredEvents> confirmation_events;
  std::list<RetiredEvents> retired_events;
  std::size_t next_event = 0;
  std::chrono::steady_clock::time_point next_attachment;
  std::optional<Error> attachment_error;
  std::optional<int32_t> provisional_slot;
  std::optional<int32_t> slot;
  std::optional<int32_t> created_slot;
  std::optional<cv::SaveRequest> deferred;
  BindingDiagnostic event_diagnostic = BindingDiagnostic::kDefault;
  bool connection_suppressed = false;
  bool log_blocked = false;
  bool log_validation_queued = false;
  bool rig_eligible = true;
  bool unresolved_pickup = false;
  bool pickup_queued = false;
  bool pickup_reported = false;
  bool departing = false;
  bool retiring_queued = false;
  bool polling_queued = false;
  bool attempted = false;
  bool retried_attachment = false;
  bool attachment_delayed = false;
  bool first_attachment = true;
  bool loading_queued = false;
  bool awaiting_initial_snapshot = false;
  bool loaded_from_title = false;
  bool preparing = false;
  bool applying = false;
  bool snapshot_blocked = false;
  bool new_game = false;
  bool at_title = false;
};

Saves& State() {
  static auto& state = *new Saves;
  return state;
}

Result<void> BackUp(const fs::path& saves) {
  const auto backup = saves.parent_path() / "SaveGames.cvap-backup";
  std::error_code error;
  if (fs::is_directory(backup, error)) return {};
  error.clear();
  if (!fs::exists(saves, error) && !error) return {};
  if (error) return Fail("cannot inspect the Code Vein save directory");

  // Finish the copy before publishing the backup directory. A failed copy is never
  // mistaken for a usable backup on the next start.
  const auto staging =
      saves.parent_path() / ("SaveGames.cvap-backup-" + archipelago::SaveBinding::Create().save_id);
  if (!fs::create_directory(staging, error)) {
    return Fail("cannot create the Code Vein backup directory");
  }
  const win32::ScopeExit cleanup([&] {
    std::error_code ignored;
    fs::remove_all(staging, ignored);
  });
  for (const auto& entry : fs::recursive_directory_iterator(saves)) {
    const auto relative = entry.path().lexically_relative(saves);
    const auto kind = entry.symlink_status().type();
    if (kind == fs::file_type::directory) {
      fs::create_directory(staging / relative, error);
    } else if (kind == fs::file_type::regular) {
      fs::copy_file(entry.path(), staging / relative, error);
    } else {
      return Fail("unexpected entry in the Code Vein save directory");
    }
    if (error) return Fail("cannot back up the Code Vein saves");
  }
  fs::rename(staging, backup, error);
  if (error) return Fail("cannot publish the Code Vein save backup");
  return {};
}

void ReportDiagnostic(const archipelago::Event& event, BindingDiagnostic diagnostic) {
  const auto& host = gml::mod::CurrentHost();
  if (const auto* problem = std::get_if<ev::BindingProblem>(&event)) {
    if (problem->kind == ev::BindingProblem::Kind::kSeedMismatch) {
      host.Error("Archipelago: this character belongs to a different room seed");
    } else {
      host.Error("Archipelago: this character belongs to a different room slot");
    }
  }
  const auto* log = std::get_if<ev::Log>(&event);
  // Library diagnostics can contain the configured URL or server-supplied text.
  if (log == nullptr || log->level == ev::Log::Level::kInfo) return;
  // The pinned library uses this diagnostic for both phases of Client::AnswerCurrentBind.
  if (diagnostic == BindingDiagnostic::kLoadFailed &&
      log->text == "could not complete the Archipelago save load") {
    return;
  }
  if ((diagnostic == BindingDiagnostic::kHandled || diagnostic == BindingDiagnostic::kFollowUp) &&
      log->text == "could not complete the Archipelago binding decision") {
    if (diagnostic == BindingDiagnostic::kFollowUp) {
      host.Error("Archipelago: character bound. A follow-up step failed. Reload to retry checks");
    }
    return;
  }
  host.Error("Archipelago: client warning. Check connection settings and check-log access");
}

void ReportDiagnostics(const std::vector<archipelago::Event>& events, std::size_t first,
                       std::size_t last,
                       BindingDiagnostic diagnostic = BindingDiagnostic::kDefault) {
  for (std::size_t index = first; index < last; ++index) {
    ReportDiagnostic(events[index], diagnostic);
  }
}

ue::Step RetireOnGameThread(ue::GameThread game_thread) {
  game_thread.Check();
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  auto& [events, reported, diagnostic] = state.retired_events.front();
  const auto remaining = events.size() - std::min(events.size(), kEventsPerStep);
  ReportDiagnostics(events, std::max(reported, remaining), events.size(), diagnostic);
  events.resize(remaining);
  if (events.empty()) state.retired_events.pop_front();
  state.retiring_queued = !state.retired_events.empty();
  return state.retiring_queued ? ue::Step::kMore : ue::Step::kDone;
}

void ScheduleRetirement(Saves& state) {
  if (!state.retired_events.empty() && !state.retiring_queued) {
    state.retiring_queued =
        ue::QueueOnGameThread("retire Archipelago events", &RetireOnGameThread).has_value();
  }
}

void Retire(Saves& state, std::vector<archipelago::Event> batch, std::size_t reported = 0,
            BindingDiagnostic diagnostic = BindingDiagnostic::kDefault) {
  if (batch.empty()) return;
  state.retired_events.push_back(
      {.events = std::move(batch), .reported = reported, .diagnostic = diagnostic});
  ScheduleRetirement(state);
}

void RetireCurrentEvents(Saves& state) {
  Retire(state, std::exchange(state.events, {}), std::exchange(state.next_event, 0),
         std::exchange(state.event_diagnostic, BindingDiagnostic::kDefault));
}

[[nodiscard]] Result<void> Attach(Saves& state, archipelago::Client& client,
                                  const archipelago::SaveBinding& binding) {
  Retire(state, client.Poll());
  client.LoadSave(binding);
  auto events = client.Poll();
  if (client.Binding().save_id != binding.save_id) {
    Retire(state, std::move(events), 0, BindingDiagnostic::kLoadFailed);
    return Fail("Archipelago did not attach the character binding");
  }
  state.log_blocked = !binding.Bound() && state.failed_unbound_log == binding.save_id;
  if (!state.log_blocked) state.failed_unbound_log.clear();
  if (!binding.Bound() && !events.empty()) {
    state.log_validation = LogValidation{.events = std::move(events), .save_id = binding.save_id};
  } else {
    Retire(state, std::move(events));
  }
  return {};
}

void ReconcilePickup(Saves& state, const archipelago::Client& client, bool bound) {
  if (state.attached_pickup == nullptr) return;
  state.pickup_reported = client.Collected(kRigPickup);
  if (state.pickup_reported) {
    // An unbound check still needs the recovery copy while it is merged into the slot log.
    *state.attached_pickup = !bound;
  }
}

void ConnectAttached(Saves& state) {
  if (!state.connection || state.connection_suppressed || state.log_validation ||
      state.log_blocked || state.departing) {
    return;
  }
  const auto& connection = *state.connection;
  state.client->Connect(connection.server, connection.slot, connection.password);
  gml::mod::CurrentHost().Info("Archipelago: connecting");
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

void RequestDisconnect(Saves& state, bool keep_save) {
  const auto& host = gml::mod::CurrentHost();
  if (state.client->RequestDisconnect()) {
    host.Info("Archipelago: disconnect requested");
    return;
  }

  host.Error("Archipelago: could not queue disconnect. Closing the client");
  auto disconnected = std::move(state.client);
  Retire(state, disconnected->Poll());
  state.failed_unbound_log.clear();
  // std-exception: performance -- A rejected disconnect must close the existing socket now.
  if (!keep_save) return;

  state.connection_suppressed = true;
  const bool restored = entry::Run("reattaching offline character", [&]() -> Result<void> {
    const auto binding = disconnected->Binding();
    disconnected.reset();
    auto offline = std::make_unique<archipelago::Client>(*state.client_config);
    const auto attached = Attach(state, *offline, binding);
    if (!attached) return attached;
    ReconcilePickup(state, *offline, binding.Bound());
    state.client = std::move(offline);
    return {};
  });
  if (!restored) {
    state.slot.reset();
    state.blocked_pickup = state.attached_pickup;
    state.attached_pickup = nullptr;
    state.attempted = false;
    state.retried_attachment = false;
  }
}

bool& PickupForBinding(Saves& state, std::string_view save_id) {
  const auto name = "cvap.rig-pickup.binding.v1." + archipelago::CheckLog::UnboundFileName(save_id);
  if (auto* pending = gml::mod::CurrentHost().State<bool>(name.c_str()); pending != nullptr) {
    return *pending;
  }
  return state.local_pickups[name];
}

bool* VerifiedSnapshot(std::string_view save_id) {
  const auto name = "cvap.verified-snapshot.v1." + archipelago::CheckLog::UnboundFileName(save_id);
  return gml::mod::CurrentHost().State<bool>(name.c_str());
}

void AdoptNewSlot(Saves& state, int32_t slot) {
  if (!state.new_game || state.created_slot == slot) return;
  // A newly created character can occupy an earlier character's native slot.
  state.initial_binding.reset();
  state.provisional_slot.reset();
  state.created_slot = slot;
}

bool OwnsPickup(const Saves& state) {
  return state.slot && state.attached_pickup != nullptr && *state.attached_pickup;
}

bool HasUnreportedPickup(const Saves& state) {
  return OwnsPickup(state) && !state.snapshot_blocked && !state.pickup_reported &&
         !state.log_validation && !state.log_blocked;
}

void Detach(Saves& state, bool attached) {
  state.client->UnloadSave();
  Retire(state, state.client->Poll());
  if (attached && state.connection) RequestDisconnect(state, false);
}

void Unload(Saves& state, bool new_game) {
  if (state.client && !state.departing) {
    // Finish validation and any pending check before reusing this client for another save.
    state.departing = state.log_validation.has_value() || HasUnreportedPickup(state);
    if (state.snapshot_blocked) state.attached_pickup = nullptr;
    if (!state.departing) {
      state.attached_pickup = nullptr;
      Detach(state, state.slot.has_value());
    }
  }
  RetireCurrentEvents(state);
  state.retired_events.splice(state.retired_events.end(), state.confirmation_events);
  ScheduleRetirement(state);
  state.slot.reset();
  state.connection_suppressed = false;
  state.rig_eligible = true;
  state.blocked_pickup = nullptr;
  state.created_slot.reset();
  state.initial_binding.reset();
  state.provisional_slot.reset();
  state.unresolved_pickup = false;
  state.attempted = false;
  state.awaiting_initial_snapshot = false;
  state.loaded_from_title = false;
  state.retried_attachment = false;
  state.attachment_delayed = false;
  state.attachment_error.reset();
  state.pickup_reported = false;
  state.snapshot_blocked = false;
  state.deferred.reset();
  state.new_game = new_game;
  if (new_game) state.at_title = false;
}

[[nodiscard]] Result<void> RecordPickup(ue::GameThread game_thread, Saves& state,
                                        const cv::PickupEvidence& pickup) {
  if (state.snapshot_blocked || !state.rig_eligible || !state.connection ||
      !state.connection->delivery_rig || !RigLocation(pickup)) {
    return {};
  }
  if (state.attached_pickup != nullptr && state.slot) {
    *state.attached_pickup = true;
    return {};
  }
  if (state.blocked_pickup != nullptr) {
    *state.blocked_pickup = true;
    return {};
  }
  if (state.attempted && !state.attachment_delayed && !state.awaiting_initial_snapshot) return {};
  const auto offline = cv::IsOffline(game_thread);
  if (!offline) return std::unexpected(offline.error());
  if (!*offline) return {};
  const auto slot = cv::CharacterSlot(game_thread);
  state.unresolved_pickup = !slot;
  if (!slot) return std::unexpected(slot.error());
  AdoptNewSlot(state, *slot);
  state.provisional_slot = *slot;
  if (std::exchange(state.attachment_delayed, false)) {
    state.attempted = false;
    state.retried_attachment = false;
  }
  return {};
}

void ReportPickup(archipelago::Client& client) {
  const auto binding = client.Binding();
  if (binding.Bound() && (binding.seed != kRigSeed || binding.slot != kRigSlot)) return;

  // The vanilla Awake MJ018 is distinct from the rig's Test Own Reward.
  const auto result = client.Check(kRigPickup);
  const auto& host = gml::mod::CurrentHost();
  switch (result) {
    case archipelago::CheckResult::kSending:
      host.Info("Archipelago: sending check {}", kRigPickup);
      break;
    case archipelago::CheckResult::kSavedOffline:
      host.Info("Archipelago: check {} queued for reconnect", kRigPickup);
      break;
    case archipelago::CheckResult::kSavedUnbound:
      host.Info("Archipelago: check {} queued for this unbound character", kRigPickup);
      break;
    case archipelago::CheckResult::kNoSave:
      host.Error("Archipelago: check {} has no attached character", kRigPickup);
      break;
  }
}

void ReportActivePickup(Saves& state) {
  if (!state.client || !HasUnreportedPickup(state)) return;
  ReportPickup(*state.client);
  // Check can accept an offline check in memory while the library cannot write its log.
  // Keep the evidence until a fresh client reads it from the bound slot's log.
  state.pickup_reported = true;
}

void ReportDepartingPickup(Saves& state) {
  if (!state.log_blocked && state.attached_pickup != nullptr && *state.attached_pickup) {
    ReportPickup(*state.client);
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

void OnEvent(ue::GameThread game_thread, const cv::Event& event) {
  game_thread.Check();
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  if (std::holds_alternative<cv::NewGame>(event.data)) {
    Unload(state, true);
  } else if (const auto* loaded = std::get_if<cv::SaveLoaded>(&event.data)) {
    Unload(state, false);
    state.loaded_from_title = loaded->from_title;
  } else if (std::holds_alternative<cv::SaveUnloaded>(event.data)) {
    Unload(state, false);
  } else if (const auto* pickup = std::get_if<cv::PickupEvidence>(&event.data)) {
    entry::Run("identifying character for Archipelago pickup",
               [&] { return RecordPickup(game_thread, state, *pickup); });
  }
}

Result<void> Store(ue::GameThread game_thread, Saves& state, int32_t slot,
                   const archipelago::SaveBinding& binding) {
  state.preparing = true;
  const win32::ScopeExit done([&] { state.preparing = false; });
  const auto record = cv::EncodeSaveRecord(slot, binding.Encode());
  if (!record) return std::unexpected(record.error());
  return cv::WriteSaveRecord(game_thread, *record);
}

[[nodiscard]] Result<bool> StoreInitialBinding(ue::GameThread game_thread, Saves& state,
                                               int32_t slot) {
  if (!state.initial_binding) state.initial_binding = archipelago::SaveBinding::Create();
  const auto& binding = *state.initial_binding;
  const auto written = Store(game_thread, state, slot, binding);
  if (!written) return std::unexpected(written.error());

  auto& pending = PickupForBinding(state, binding.save_id);
  if (state.unresolved_pickup || state.provisional_slot == slot) pending = true;
  state.unresolved_pickup = false;
  state.provisional_slot.reset();
  state.blocked_pickup = &pending;
  state.awaiting_initial_snapshot = false;
  state.initial_binding.reset();
  state.attempted = false;
  gml::mod::CurrentHost().Info("character binding: first snapshot slot {}", slot);
  return true;
}

Result<bool> BeforeAttachment(ue::GameThread game_thread, Saves& state, cv::SaveRequest request) {
  const auto record = cv::ReadSaveRecord(game_thread);
  if (!record) return std::unexpected(record.error());
  const bool invalidated = cv::IsInvalidatedSaveRecord(*record);
  if (invalidated && (!state.new_game || !state.initial_binding || !state.created_slot)) {
    return Fail("character save blocked while the binding record is invalidated");
  }
  if (request.slot < 0 && !state.new_game) return true;

  // An installed guard can see the previous generation's live record before the load job
  // runs. A native explicit slot change would otherwise copy that record to the wrong file.
  const bool has_record =
      !invalidated && !record->empty() && (!state.new_game || !cv::IsEmptySaveRecord(*record));
  if (!has_record && !state.new_game) return true;
  if (invalidated && request.slot >= 0) {
    // A rejected first save never ran the native writer that switches the active slot.
    if (state.created_slot != request.slot) {
      return Fail("character save retry requested for a different slot");
    }
  } else if (request.slot < 0 || has_record) {
    const auto active = cv::CharacterSlot(game_thread);
    if (!active) return std::unexpected(active.error());
    if (request.slot >= 0 && request.slot != *active) {
      return Fail("character save requested for a different slot");
    }
    if (invalidated && state.created_slot != *active) {
      return Fail("character save retry requested for a different slot");
    }
    request.slot = *active;
  }
  AdoptNewSlot(state, request.slot);
  if (has_record) return true;

  const auto offline = cv::IsOffline(game_thread);
  if (!offline) return std::unexpected(offline.error());
  if (!*offline) return true;
  return StoreInitialBinding(game_thread, state, request.slot);
}

[[nodiscard]] std::unexpected<Error> RetryAttachment(Saves& state, Error error) {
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

[[nodiscard]] Result<std::optional<archipelago::SaveBinding>> ReadBinding(
    ue::GameThread game_thread, Saves& state, int32_t slot) {
  const auto record = cv::ReadSaveRecord(game_thread);
  if (!record) return RetryAttachment(state, record.error());
  const auto decoded = cv::DecodeSaveRecord(slot, *record);
  if (!decoded) {
    state.provisional_slot.reset();
    state.blocked_pickup = nullptr;
    return std::unexpected(decoded.error());
  }
  if (!*decoded) return std::nullopt;

  auto binding = archipelago::SaveBinding::Decode(**decoded);
  if (!binding || binding->save_id.empty()) {
    state.provisional_slot.reset();
    state.blocked_pickup = nullptr;
    return Fail("invalid or unsupported Archipelago binding");
  }
  return binding;
}

[[nodiscard]] Result<void> AttachCharacter(Saves& state, const archipelago::SaveBinding& binding,
                                           bool& pending) {
  const auto attached = Attach(state, *state.client, binding);
  if (!attached) {
    state.blocked_pickup = &pending;
    return RetryAttachment(state, attached.error());
  }
  state.blocked_pickup = nullptr;
  return {};
}

bool SnapshotReady(const Saves& state, std::string_view save_id) {
  auto* verified = VerifiedSnapshot(save_id);
  if (state.loaded_from_title) {
    if (verified != nullptr) *verified = true;
    return true;
  }
  if (verified != nullptr && *verified) return true;
  gml::mod::CurrentHost().Info(
      "Archipelago: return to the title and load the saved character to start its connection");
  return false;
}

Result<void> Load(ue::GameThread game_thread, Saves& state, int32_t slot) {
  AdoptNewSlot(state, slot);
  if (std::exchange(state.unresolved_pickup, false)) state.provisional_slot = slot;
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
    state.rig_eligible = false;
    return Fail(
        "character has no Archipelago binding. Create a new Offline character with the mod active");
  }

  const auto& binding = **existing;
  auto& pending = PickupForBinding(state, binding.save_id);
  state.rig_eligible =
      !binding.Bound() || RigBindingAllowed(true, false, binding.seed, binding.slot);
  const bool provisional = std::exchange(state.provisional_slot, std::nullopt) == slot;
  pending = state.rig_eligible && (pending || provisional);

  if (!SnapshotReady(state, binding.save_id)) {
    state.blocked_pickup = &pending;
    return {};
  }

  const bool first_attachment = std::exchange(state.first_attachment, false);
  const auto attached = AttachCharacter(state, binding, pending);
  if (!attached) return attached;
  state.slot = slot;
  state.attached_pickup = &pending;
  state.attachment_error.reset();
  if (state.rig_eligible && (first_attachment || !binding.Bound())) {
    ReconcilePickup(state, *state.client, binding.Bound());
  }

  gml::mod::CurrentHost().Info("character binding: restored slot {} ({} bytes)", slot,
                               binding.Encode().size());
  ConnectAttached(state);
  return {};
}

[[nodiscard]] Result<std::optional<Connection>> ReadConnection(const fs::path& path) {
  // NOLINTNEXTLINE(bugprone-unsafe-functions) -- Opens the local config for reading only.
  const win32::Handle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                       OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
  if (!file) {
    const auto error = GetLastError();
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
      return std::nullopt;
    }
    return Fail("cannot open archipelago.cfg");
  }
  std::array<char, 4097> bytes{};
  DWORD read = 0;
  if (ReadFile(file.Get(), bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) == 0) {
    return Fail("cannot read archipelago.cfg");
  }
  if (read == bytes.size()) return Fail("archipelago.cfg exceeds 4096 bytes");
  return ParseConnection(std::string_view(bytes.data(), read));
}

void CaptureBindingEvents(Saves& state, Confirmation outcome) {
  if (outcome == Confirmation::kExpired) return;
  auto events = state.client->Poll();
  if (events.empty()) return;
  const auto diagnostic = outcome == Confirmation::kBound && !state.snapshot_blocked
                              ? BindingDiagnostic::kFollowUp
                              : BindingDiagnostic::kHandled;
  state.confirmation_events.push_back(
      {.events = std::move(events), .reported = 0, .diagnostic = diagnostic});
}

void ProposeBinding(ue::GameThread game_thread, Saves& state,
                    const archipelago::event::BindProposed& proposal) {
  // The rig IDs are valid only in Vein's slot in the fixed #19 fixture.
  if (!RigBindingAllowed(state.connection && state.connection->delivery_rig,
                         OwnsPickup(state) || state.client->Collected(kRigPickup), proposal.seed,
                         proposal.slot)) {
    if (state.client->AnswerBind(proposal.proposal_id, archipelago::BindDecision::kDecline)) {
      RequestDisconnect(state, true);
      gml::mod::CurrentHost().Error("Archipelago: the delivery rig requires the Vein slot");
    }
    return;
  }

  entry::Run("binding character to Archipelago", [&]() -> Result<void> {
    // The seed and name can each escape to three bytes per input byte. Allow room for
    // the slot number and changes to the binding's fixed fields (archipelago/SPEC.md).
    auto growth = (3 * (proposal.seed.size() + proposal.slot_name.size())) + 32;
    const auto player_size = std::to_string(proposal.slot).size();
    if (player_size > 2) {
      // Binding replaces the two-byte unbound player (-1) on each unbound pickup receipt.
      const auto binding = state.client->Binding();
      const auto unbound =
          std::ranges::count(binding.pickups, -1, &archipelago::PickupGrant::player);
      growth += (player_size - 2) * static_cast<std::size_t>(unbound);
    }
    const auto proposal_id = proposal.proposal_id;
    auto confirmation = Confirmation::kExpired;
    const auto bound =
        WithBinding(game_thread, growth,
                    ConfirmProposal{.id = proposal_id, .confirmation = std::ref(confirmation)});
    CaptureBindingEvents(state, confirmation);
    if (!bound && confirmation == Confirmation::kBound && state.snapshot_blocked) {
      RequestDisconnect(state, true);
      return Fail("Archipelago could not store the binding in the character. " +
                  bound.error().message);
    }

    if ((!bound || confirmation == Confirmation::kIncomplete) &&
        state.client->AnswerBind(proposal_id, archipelago::BindDecision::kDecline)) {
      RequestDisconnect(state, true);
    }
    if (bound && confirmation == Confirmation::kIncomplete) {
      return Fail(std::string(kIncompleteBinding));
    }
    return bound;
  });
}

template <typename Event>
void Report(const Event& event) {
  const auto& host = gml::mod::CurrentHost();
  if constexpr (std::is_same_v<Event, ev::Connected>) {
    host.Info("Archipelago: connected as slot {}", event.slot);
  } else if constexpr (std::is_same_v<Event, ev::Disconnected>) {
    host.Info("Archipelago: disconnected");
  } else if constexpr (std::is_same_v<Event, ev::Refused>) {
    host.Error("Archipelago: room refused the connection. Check your slot and password");
  } else if constexpr (std::is_same_v<Event, ev::SaveBound>) {
    host.Info("Archipelago: character bound to slot {}, {} offline checks merged",
              event.binding.slot, event.merged_checks);
  } else if constexpr (std::is_same_v<Event, ev::CheckConfirmed>) {
    host.Info("Archipelago: confirmed check {}", event.location);
  } else if constexpr (std::is_same_v<Event, ev::ServerRollback>) {
    host.Error("Archipelago: the room lost progress. Ask the host to restore its latest save");
  } else if constexpr (std::is_same_v<Event, ev::ServerRollbackResolved>) {
    host.Info("Archipelago: room progress restored");
  }
}

void ReportEvent(const Saves& state, const archipelago::Event& event) {
  if (state.snapshot_blocked && std::holds_alternative<ev::SaveBound>(event)) return;
  ReportDiagnostic(event, state.event_diagnostic);
  std::visit([](const auto& value) { Report(value); }, event);
}

ue::Step PollOnGameThread(ue::GameThread game_thread) {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  state.polling_queued = false;
  if (!state.client || !state.slot || !state.connection || state.log_validation ||
      state.log_blocked || !cv::InField(game_thread)) {
    return ue::Step::kDone;
  }
  if (state.next_event == state.events.size()) {
    if (state.confirmation_events.empty()) {
      state.events = state.client->Poll();
      state.event_diagnostic = BindingDiagnostic::kDefault;
    } else {
      state.events = std::move(state.confirmation_events.front().events);
      state.event_diagnostic = state.confirmation_events.front().diagnostic;
      state.confirmation_events.pop_front();
    }
    state.next_event = 0;
  }
  if (state.events.empty()) return ue::Step::kDone;

  const auto& event = state.events[state.next_event++];
  if (const auto* proposal = std::get_if<archipelago::event::BindProposed>(&event)) {
    ProposeBinding(game_thread, state, *proposal);
  } else {
    ReportEvent(state, event);
  }
  state.polling_queued = state.next_event < state.events.size();
  if (state.polling_queued) return ue::Step::kMore;

  RetireCurrentEvents(state);
  return ue::Step::kDone;
}

}  // namespace

Result<void> Start(const std::filesystem::path& saves) {
  const auto backed_up = BackUp(saves);
  if (!backed_up) return backed_up;

  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  archipelago::Config config;
  config.game = "Code Vein";
  config.mod_version = CVAP_VERSION;
  config.check_log_dir = saves / "archipelago";
  state.client_config = std::move(config);
  state.client = std::make_unique<archipelago::Client>(*state.client_config);
  entry::Run("reading Archipelago config", [&]() -> Result<void> {
    auto connection = ReadConnection(saves.parent_path() / "archipelago.cfg");
    if (!connection) return std::unexpected(connection.error());
    state.connection = std::move(*connection);
    return {};
  });
  cv::Subscribe(&OnEvent);
  return {};
}

void Stop() {
  cv::Unsubscribe(&OnEvent);
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  const win32::ScopeExit cleanup([&] {
    state.client.reset();
    state.client_config.reset();
    state.initial_binding.reset();
    state.connection.reset();
    state.attached_pickup = nullptr;
    state.blocked_pickup = nullptr;
    state.local_pickups.clear();
    state.provisional_slot.reset();
    state.unresolved_pickup = false;
    state.events = std::vector<archipelago::Event>();
    state.log_validation.reset();
    state.confirmation_events.clear();
    state.retired_events.clear();
  });
  entry::Run("finishing character's Archipelago check", [&] {
    while (state.log_validation) ValidateLogStep(state);
    if (state.departing) {
      ReportDepartingPickup(state);
    } else {
      ReportActivePickup(state);
    }
  });
  if (state.client) {
    state.client->UnloadSave();
    const auto events = state.client->Poll();
    ReportDiagnostics(events, 0, events.size());
  }
  ReportDiagnostics(state.events, state.next_event, state.events.size(), state.event_diagnostic);
  for (const auto& batch : state.retired_events) {
    ReportDiagnostics(batch.events, batch.reported, batch.events.size(), batch.diagnostic);
  }
  for (const auto& batch : state.confirmation_events) {
    ReportDiagnostics(batch.events, batch.reported, batch.events.size(), batch.diagnostic);
  }
  if (state.unresolved_pickup || state.provisional_slot) {
    gml::mod::CurrentHost().Error(
        "Archipelago: pickup could not be linked to a character before unload");
  }
}

static Result<void> LoadInField(ue::GameThread game_thread, Saves& state) {
  state.attempted = true;
  state.attachment_delayed = false;
  const auto offline = cv::IsOffline(game_thread);
  if (!offline) return std::unexpected(offline.error());
  if (!*offline && !state.new_game) return {};
  const auto slot = cv::CharacterSlot(game_thread);
  if (!slot) return RetryAttachment(state, slot.error());
  AdoptNewSlot(state, *slot);
  if (!*offline) return {};
  if (!state.client) {
    state.client = std::make_unique<archipelago::Client>(*state.client_config);
    state.failed_unbound_log.clear();
    state.first_attachment = true;
  }
  return Load(game_thread, state, *slot);
}

static ue::Step LoadOnGameThread(ue::GameThread game_thread) {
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

void OnTick(ue::GameThread game_thread) {
  const bool title = cv::AtTitle(game_thread);
  if (!title && !cv::InField(game_thread)) return;
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  if (!state.client_config) return;
  if (title) {
    if (!std::exchange(state.at_title, true)) Unload(state, false);
  }
  if (state.log_validation && (state.slot || state.departing) && !state.log_validation_queued) {
    state.log_validation_queued =
        ue::QueueOnGameThread("validate unbound Archipelago log", &ValidateLogOnGameThread)
            .has_value();
  }
  if (state.client && !state.log_validation && (state.departing || HasUnreportedPickup(state)) &&
      !state.pickup_queued) {
    state.pickup_queued =
        ue::QueueOnGameThread("Archipelago pickup check", &SendPickupOnGameThread).has_value();
  }
  if (title) return;
  state.at_title = false;
  if (state.attachment_delayed) ResumeAttachment(state, std::chrono::steady_clock::now());
  if (state.client && state.slot && state.connection && !state.log_validation &&
      !state.log_blocked && !state.polling_queued) {
    state.polling_queued =
        ue::QueueOnGameThread("Archipelago events", &PollOnGameThread).has_value();
  }
  if (state.attempted || state.loading_queued || state.departing || state.snapshot_blocked ||
      !cv::SaveHooksInstalled(game_thread)) {
    return;
  }
  const auto queued = ue::QueueOnGameThread("load character binding", &LoadOnGameThread);
  state.loading_queued = queued.has_value();
}

Result<bool> BeforeSave(ue::GameThread game_thread, cv::SaveRequest request) {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  if (!state.client_config || !cv::SaveHooksInstalled(game_thread)) return true;
  if (state.snapshot_blocked && !state.applying) {
    return Fail("character save blocked after a binding failure");
  }
  if (state.preparing) return false;
  if (!state.slot) return BeforeAttachment(game_thread, state, request);
  if (!state.client) return Fail("character save blocked while the binding is unavailable");
  if (request.slot < 0) {
    const auto active_slot = cv::CharacterSlot(game_thread);
    if (!active_slot) return std::unexpected(active_slot.error());
    request.slot = *active_slot;
  }

  if (*state.slot != request.slot) return Fail("character save requested for a different slot");

  if (state.applying) {
    // If both flavors were requested in the same operation, a synchronous save satisfies both.
    if (!state.deferred || !request.async) state.deferred = request;
    return false;
  }

  const auto written = Store(game_thread, state, request.slot, state.client->Binding());
  if (!written) return std::unexpected(written.error());
  gml::mod::CurrentHost().Info("character binding: snapshot slot {}", request.slot);
  return true;
}

Result<void> WithBinding(ue::GameThread game_thread, std::size_t max_growth,
                         const std::function<Result<void>(archipelago::Client&)>& apply) {
  game_thread.Check();
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  if (!state.client || !state.slot || !cv::InField(game_thread) || state.snapshot_blocked ||
      state.applying || state.preparing) {
    return Fail("no active character binding for the operation");
  }

  const std::size_t current_size = state.client->Binding().Encode().size();
  if (current_size > cv::kSaveRecordLimit || max_growth > cv::kSaveRecordLimit - current_size) {
    return Fail("the operation would exceed character binding capacity");
  }
  const auto offline = cv::RequireOfflineField(game_thread);
  if (!offline) return offline;
  {
    state.applying = true;
    state.snapshot_blocked = true;
    const win32::ScopeExit done([&] { state.applying = false; });
    const auto invalidated = cv::InvalidateSaveRecord(game_thread);
    if (!invalidated) return invalidated;
    const Result<void> applied = apply(*state.client);
    if (!applied) return applied;

    // Keep the live table current during the interval when the development host replaces
    // the DLL and its hooks. The file still changes only through a native save.
    const auto written = Store(game_thread, state, *state.slot, state.client->Binding());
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

}  // namespace cvap::ap
