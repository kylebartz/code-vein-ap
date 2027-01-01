// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/save_binding.h"

#ifdef _WIN32
#include <windows.h>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#ifndef _WIN32
#include <fstream>
#include <ios>
#endif
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "gml/archipelago/client.h"
#include "gml/mod.h"

#include "ap/config.h"
#include "ap/generated.h"
#include "base/entry.h"
#include "base/error.h"
#include "base/scope_exit.h"
#ifdef _WIN32
#include "base/win32.h"
#endif
#include "ap/new_game.h"
#include "ap/runtime.h"
#include "cv/arena_gate.h"
#include "cv/bosses.h"
#include "cv/chests.h"
#include "cv/collected_triggers.h"
#include "cv/events.h"
#include "cv/flow.h"
#include "cv/grants.h"
#include "cv/pickups.h"
#include "cv/save.h"
#include "ue/game_thread.h"

namespace cvap::ap {

namespace runtime {

Saves& State() {
  static auto& state = *new Saves;
  return state;
}

[[nodiscard]] static Result<void> BackUp(const fs::path& saves) {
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
  const ScopeExit cleanup([&] {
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

static void Unload(Saves& state, bool new_game) {
#ifdef CVAP_DEV
  ++state.identity_generation;
#endif
  if (state.client && !state.departing) {
    // Finish validation and any pending check before reusing this client for another save.
    state.departing =
        state.log_validation.has_value() || HasUnreportedPickup(state) || GoalReportable(state);
    // A blocked snapshot leaves the evidence and the victory in the host, unreported: the
    // departure below must not report them once Unload has cleared the block.
    if (state.snapshot_blocked) {
      state.attached_pickup.reset();
      state.attached_goal = nullptr;
    }
    if (!state.departing) {
      state.attached_pickup.reset();
      state.attached_goal = nullptr;
      Detach(state, state.slot.has_value());
    }
  }
  RetireCurrentEvents(state);
  state.retired_events.splice(state.retired_events.end(), state.confirmation_events);
  ScheduleRetirement(state);
  state.slot.reset();
  state.bind_request.reset();
  state.connection_suppressed = false;
  state.pickup_eligible = true;
  state.blocked_pickup.reset();
  state.created_slot.reset();
  state.first_snapshot_id.reset();
  state.first_save_attempt = 0;
  state.initial_binding.reset();
  state.provisional_slot.reset();
  state.unresolved_pickups = 0;
  state.provisional_pickups = 0;
  state.attempted = false;
  state.online_load = false;
  state.online_warning_done = false;
  state.online_warning_wait_ticks = 0;
  state.load_notice = runtime::LoadNotice::kNone;
  state.load_notice_shown = false;
  state.load_notice_wait_ticks = 0;
  state.awaiting_initial_snapshot = false;
  state.loaded_from_title = false;
  state.retried_attachment = false;
  state.attachment_delayed = false;
  state.attachment_error.reset();
  state.reported_pickups = 0;
  state.snapshot_blocked = false;
  state.deferred.reset();
  ResetDelivery(state);
  state.new_game = new_game;
  state.new_game_saved = false;
  state.first_save_started = false;
  if (new_game) state.at_title = false;
}

static void OnEvent(ue::GameThread game_thread, const cv::Event& event) {
  game_thread.Check();
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  if (std::holds_alternative<cv::NewGame>(event.data)) {
    // A fresh flow watcher also emits NewGame when its first state is AvatarCreation.
    const bool continuing = NeedsTitleLoad(state) && !state.at_title;
    if (continuing && state.creation->phase != CreationPhase::kAwaitingPreparation) return;
    // Preserve the observed flow on early reload. The save guard rechecks Offline at capture.
    Unload(state, true);
    if (state.creation != nullptr && !continuing) {
      const auto mode = cv::IsOffline(game_thread);
      const bool offline = mode.value_or(false);
      *state.creation = {.phase =
                             offline ? CreationPhase::kAwaitingPreparation : CreationPhase::kNone};
      if (mode && !offline && state.connection) {
        gml::mod::CurrentHost().Info(
            "Archipelago: the game is in Online mode, so this new character won't be an "
            "Archipelago character. Quit to the title, choose Offline and start a new game");
      }
    }
  } else if (std::holds_alternative<cv::NewGameSaved>(event.data)) {
    const auto published = cv::TakePublishedSaveAttempt(game_thread);
    state.new_game_saved = state.new_game;
    state.first_save_started = published != 0 && published == state.first_save_attempt;
    if (state.new_game_saved && !state.slot) state.attempted = false;
  } else if (const auto* loaded = std::get_if<cv::SaveLoaded>(&event.data)) {
    Unload(state, false);
    state.loaded_from_title = loaded->from_title;
    if (loaded->from_title && state.creation != nullptr) *state.creation = {};
  } else if (std::holds_alternative<cv::SaveUnloaded>(event.data)) {
    Unload(state, false);
  } else if (const auto* pickup = std::get_if<cv::PickupEvidence>(&event.data)) {
    entry::Run("identifying character for Archipelago pickup",
               [&] { return RecordPickup(game_thread, state, *pickup); });
  } else if (const auto* opened = std::get_if<cv::ChestOpened>(&event.data)) {
    entry::Run("recording Archipelago chest check",
               [&] { return RecordChest(game_thread, state, *opened); });
  } else if (const auto* rewards = std::get_if<cv::BossRewards>(&event.data)) {
    entry::Run("recording Archipelago boss check", [&] { return CheckBossAward(state, *rewards); });
    entry::Run("recording the Archipelago goal",
               [&] { return RecordGoal(game_thread, state, *rewards); });
  }
}

[[nodiscard]] static Result<std::optional<Connection>> ReadConnection(const fs::path& path) {
#ifdef _WIN32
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
#else
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    std::error_code error;
    if (!fs::exists(path, error) && !error) return std::nullopt;
    return Fail("cannot open archipelago.cfg");
  }
  std::array<char, 4097> bytes{};
  file.read(bytes.data(), bytes.size());
  const auto read = static_cast<std::size_t>(file.gcount());
  if (file.bad() || (file.fail() && !file.eof())) return Fail("cannot read archipelago.cfg");
  if (read == bytes.size()) return Fail("archipelago.cfg exceeds 4096 bytes");
  return ParseConnection(std::string_view(bytes.data(), read));
#endif
}

}  // namespace runtime

namespace archipelago = gml::archipelago;
using runtime::BackUp;
using runtime::DeliverOnGameThread;
using runtime::DeliveryPending;
using runtime::FinishDeparture;
using runtime::HasUnreportedPickup;
using runtime::LoadOnGameThread;
using runtime::OnEvent;
using runtime::PollOnGameThread;
using runtime::QueuePartnerCheck;
using runtime::ReadConnection;
using runtime::ReportActivePickup;
using runtime::ReportDiagnostics;
using runtime::ResumeAttachment;
using runtime::Saves;
using runtime::SendPickupOnGameThread;
using runtime::State;
using runtime::Unload;
using runtime::ValidateLogOnGameThread;
using runtime::ValidateLogStep;

Result<void> Start(const std::filesystem::path& saves) {
  const auto backed_up = BackUp(saves);
  if (!backed_up) return backed_up;

  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  state.creation =
      gml::mod::CurrentHost().State<runtime::PendingCreation>("cvap.creation-pending.v4");
  archipelago::Config config;
  config.game = "Code Vein";
  config.mod_version = CVAP_VERSION;
  config.check_log_dir = saves / "archipelago";
  state.client_config = std::move(config);
  state.client = std::make_unique<archipelago::Client>(*state.client_config);
  state.bind_request.reset();
  state.room_regen.reset();
  state.room_compatible.reset();
  state.room_extra_pickups.reset();
  state.room_oliver_seal.reset();
  entry::Run("reading Archipelago config", [&]() -> Result<void> {
    auto connection = ReadConnection(saves.parent_path() / "archipelago.cfg");
    if (!connection) return std::unexpected(connection.error());
    state.connection = std::move(*connection);
    return {};
  });
  state.consent = NewGameConsent(runtime::ConsentMode(state));
  cv::Subscribe(&OnEvent);
  return {};
}

bool Configured() {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  return state.connection.has_value();
}

// The game thread's part of the stop: the session read now gives the permission to report.
static void FinishOnGameThread(ue::GameThread game_thread) {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  cv::ReleaseArenaGate(game_thread);  // whatever the client: nothing the mod closed stays closed
  cv::ReleaseCollectedTriggers(game_thread);  // nor anything it hid stays hidden
  if (!state.client) return;
  while (state.log_validation) ValidateLogStep(state);
  if (state.departing) {
    FinishDeparture(game_thread, state);
  } else if (cv::RequireQuietSession(game_thread)) {
    ReportActivePickup(state);
    ReportActiveGoal(game_thread, state);
  }
}

void FinishChecks() {
  if (!ue::Ticked()) return;
  constexpr std::chrono::seconds kFinishTimeout{2};
  const auto ran = ue::RunOnGameThread(&FinishOnGameThread, kFinishTimeout);
  if (!ran) {
    gml::mod::CurrentHost().Error("Archipelago: pending check kept for the next load: {}",
                                  ran.error().message);
  }
}

void Stop() {
  cv::Unsubscribe(&OnEvent);
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  const ScopeExit cleanup([&] {
    state.client.reset();
    state.client_config.reset();
    state.initial_binding.reset();
    state.first_snapshot_id.reset();
    state.first_save_attempt = 0;
    state.slot.reset();
    state.attempted = false;
    state.loaded_from_title = false;
    state.new_game = false;
    state.new_game_saved = false;
    state.first_save_started = false;
    state.at_title = false;
    state.connection.reset();
    state.consent = NewGameConsent{};
    state.binding_active = false;
    state.pending_room.reset();
    state.bind_request.reset();
    state.attached_pickup.reset();
    state.attached_goal = nullptr;
    state.blocked_pickup.reset();
    state.creation = nullptr;
    state.local_pickups.clear();
    state.local_extra_pickups.clear();
    state.local_goals.clear();
    state.provisional_slot.reset();
    state.unresolved_pickups = 0;
    state.provisional_pickups = 0;
    state.events = std::vector<archipelago::Event>();
    state.log_validation.reset();
    state.confirmation_events.clear();
    state.retired_events.clear();
    // The closing queue drops a waiting delivery job; a later start queues a new one.
    runtime::ResetDelivery(state);
    state.delivery_queued = false;
    state.online_load = false;
    state.online_warning_done = false;
    state.online_warning_queued = false;
    state.online_warning_wait_ticks = 0;
    state.load_notice = runtime::LoadNotice::kNone;
    state.load_notice_shown = false;
    state.load_notice_queued = false;
    state.load_notice_wait_ticks = 0;
  });
  // The check itself was reported, or kept, by FinishChecks on the game thread.
  entry::Run("finishing character's Archipelago log validation", [&] {
    while (state.log_validation) ValidateLogStep(state);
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
  if (state.unresolved_pickups != 0 || state.provisional_slot) {
    gml::mod::CurrentHost().Error(
        "Archipelago: pickup could not be linked to a character before unload");
  }
}

bool CharacterReady(ue::GameThread game_thread) {
  game_thread.Check();
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  if (!state.client || !state.slot || state.snapshot_blocked || state.applying || state.preparing ||
      state.departing || state.log_validation || state.log_blocked) {
    return false;
  }
  return runtime::RequireAttachedField(game_thread, *state.slot).has_value();
}

OliverEntry OliverEntryFor(ue::GameThread game_thread) {
  game_thread.Check();
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  return runtime::OliverEntryOf(state);
}

static bool NeedsOnlineWarning(const Saves& state) {
  return state.online_load && state.connection && !state.online_warning_done && !state.slot;
}

static ue::Step WarnOnline(ue::GameThread game_thread) {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  state.online_warning_queued = false;
  if (!NeedsOnlineWarning(state)) return ue::Step::kDone;

  entry::Run("warning about Online mode", [&]() -> Result<void> {
    // A prepared Offline save already has an identity even if the field now reads Online.
    const bool needs_new_game = state.new_game && !state.first_snapshot_id;
    constexpr std::u16string_view kNewGame =
        u"Archipelago: Online mode. Quit to the title, choose Offline and start a new game.";
    static_assert(kNewGame.size() <= runtime::kOnlineMode.size());

    const auto offline = cv::IsOffline(game_thread);
    if (offline && !*offline && !cv::FieldNoticeReady(game_thread)) {
      // A loading fade or menu can outlast the popup. Recheck in half a second at 60 Hz.
      state.online_warning_wait_ticks = 30;
      return {};
    }

    state.online_warning_done = true;
    if (!offline) return std::unexpected(offline.error());
    if (*offline) return {};
    return cv::ShowFieldNotice(game_thread, needs_new_game ? kNewGame : runtime::kOnlineMode);
  });
  return ue::Step::kDone;
}

static void QueueOnlineWarning(Saves& state) {
  if (!NeedsOnlineWarning(state) || state.online_warning_queued) return;
  if (state.online_warning_wait_ticks > 0) {
    --state.online_warning_wait_ticks;
    return;
  }
  state.online_warning_queued =
      ue::QueueOnGameThread("Archipelago Online warning", &WarnOnline).has_value();
}

static bool NeedsLoadNotice(const Saves& state) {
  return state.connection && state.load_notice != runtime::LoadNotice::kNone &&
         !state.load_notice_shown && !state.departing;
}

// Each names the way back to another character: the field menu's Quit Game, then the title's
// Load list (research/save.md, "Verification after loading"). The Mistle's return saves first.
constexpr std::u16string_view kNoRecordNotice =
    u"Archipelago: No AP record. Quit to the title and load another or start a new Offline game.";
constexpr std::u16string_view kUnreadableNotice =
    u"Archipelago: This character's AP record can't be read. Quit to the title and load another.";
constexpr std::u16string_view kOtherRoomNotice =
    u"Archipelago: This character belongs to another room. Check your server or load another.";
// The popup showed the Online warning whole (research/pickups.md, "Notice runs").
static_assert(std::max({kNoRecordNotice.size(), kUnreadableNotice.size(),
                        kOtherRoomNotice.size()}) <= runtime::kOnlineMode.size());

static std::u16string_view LoadNoticeText(runtime::LoadNotice notice) {
  switch (notice) {
    case runtime::LoadNotice::kNoRecord:
      return kNoRecordNotice;
    case runtime::LoadNotice::kUnreadable:
      return kUnreadableNotice;
    case runtime::LoadNotice::kOtherKind:
    case runtime::LoadNotice::kOtherRoom:
    case runtime::LoadNotice::kNone:
      break;
  }
  return kOtherRoomNotice;
}

// Tells the reason once the field can show it, as the Online warning waits.
static ue::Step TellLoadNotice(ue::GameThread game_thread) {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  state.load_notice_queued = false;
  if (!NeedsLoadNotice(state)) return ue::Step::kDone;

  entry::Run("telling why the character can't play Archipelago", [&]() -> Result<void> {
    if (!cv::FieldNoticeReady(game_thread)) {
      state.load_notice_wait_ticks = 30;  // half a second at 60 Hz
      return {};
    }
    state.load_notice_shown = true;
    return cv::ShowFieldNotice(game_thread, LoadNoticeText(state.load_notice));
  });
  return ue::Step::kDone;
}

static void QueueLoadNotice(Saves& state) {
  if (!NeedsLoadNotice(state) || state.load_notice_queued) return;
  if (state.load_notice_wait_ticks > 0) {
    --state.load_notice_wait_ticks;
    return;
  }
  state.load_notice_queued =
      ue::QueueOnGameThread("Archipelago load notice", &TellLoadNotice).has_value();
}

void OnTick(ue::GameThread game_thread) {
  const bool title = cv::AtTitle(game_thread);
  const bool field = !title && cv::InField(game_thread);
  // A pickup outside a settled field, or after one, never uses the last field's rules.
  if (!field) {
    cv::SetGroundRules(game_thread, {});
    cv::SetChestRules(game_thread, {});
    cv::SetBossRule(game_thread, std::nullopt);
  }
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  // The loading frames between two fields: the next settled field is a new one for the partner.
  if (!field) {
    state.partner_in_field = false;
    state.gate_in_field = false;
    cv::DropArenaDenial(game_thread);
    state.collected_in_field = false;
  }
  if (!title && !field) return;
  if (field) {
    runtime::PublishGroundRules(game_thread, state);
    // Before the client check: a trigger an earlier load hid is shown again whatever the client.
    runtime::QueueCollectedTriggers(state);
  }
  if (!state.client_config) return;
  if (title) {
    if (!std::exchange(state.at_title, true)) Unload(state, false);
  }
  if (state.log_validation && (state.slot || state.departing) && !state.log_validation_queued) {
    state.log_validation_queued =
        ue::QueueOnGameThread("validate unbound Archipelago log", &ValidateLogOnGameThread)
            .has_value();
  }
  if (state.client && !state.log_validation &&
      (state.departing || HasUnreportedPickup(state) || GoalReportable(state)) &&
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
  if (!state.delivery_queued && !state.log_validation && DeliveryPending(state)) {
    state.delivery_queued =
        ue::QueueOnGameThread("Archipelago delivery", &DeliverOnGameThread).has_value();
  }
  QueueOnlineWarning(state);
  QueueLoadNotice(state);
  QueuePartnerCheck(state);
  runtime::QueueOliverGate(state);
  if (state.attempted || state.loading_queued || state.departing || state.snapshot_blocked ||
      !cv::SaveHooksInstalled(game_thread)) {
    return;
  }
  const auto queued = ue::QueueOnGameThread("load character binding", &LoadOnGameThread);
  state.loading_queued = queued.has_value();
}

}  // namespace cvap::ap
