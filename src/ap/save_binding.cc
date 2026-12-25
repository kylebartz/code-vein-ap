// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/save_binding.h"

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <variant>

#include "gml/archipelago/client.h"
#include "gml/archipelago/items.h"
#include "gml/mod.h"

#include "base/entry.h"
#include "base/error.h"
#include "base/win32.h"
#include "cv/events.h"
#include "cv/flow.h"
#include "cv/save.h"
#include "cv/save_record.h"
#include "ue/game_thread.h"

namespace cvap::ap {

namespace {

namespace archipelago = gml::archipelago;
namespace fs = std::filesystem;

struct Saves {
  // Protects the client and reload state against shutdown during a save hook. A nested
  // save request on the game thread enters recursively and is rejected during preparation.
  std::recursive_mutex mutex;
  std::unique_ptr<archipelago::Client> client;
  std::optional<int32_t> slot;
  bool attempted = false;
  bool loading_queued = false;
  bool preparing = false;
  bool applying = false;
  bool snapshot_blocked = false;
  std::optional<cv::SaveRequest> deferred;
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

void Unload(Saves& state, bool new_game) {
  state.client->UnloadSave();
  state.slot.reset();
  state.attempted = false;
  state.snapshot_blocked = false;
  state.deferred.reset();
  state.new_game = new_game;
  if (new_game) state.at_title = false;
}

void OnFlow(ue::GameThread game_thread, const cv::Event& event) {
  game_thread.Check();
  if (!std::holds_alternative<cv::NewGame>(event.data)) return;
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  if (state.client) Unload(state, true);
}

Result<void> Store(ue::GameThread game_thread, Saves& state, int32_t slot,
                   const archipelago::SaveBinding& binding) {
  state.preparing = true;
  const win32::ScopeExit done([&] { state.preparing = false; });
  const auto record = cv::EncodeSaveRecord(slot, binding.Encode());
  if (!record) return std::unexpected(record.error());
  return cv::WriteSaveRecord(game_thread, *record);
}

Result<bool> BeforeAttachment(ue::GameThread game_thread, Saves& state, cv::SaveRequest request) {
  if (request.slot < 0 && !state.new_game) return true;
  const auto record = cv::ReadSaveRecord(game_thread);
  if (!record) return std::unexpected(record.error());

  // An installed guard can see the previous generation's live record before the load job
  // runs. A native explicit slot change would otherwise copy that record to the wrong file.
  if (record->empty() && !state.new_game) return true;
  if (request.slot < 0 || !record->empty()) {
    const auto active = cv::CharacterSlot(game_thread);
    if (!active) return std::unexpected(active.error());
    if (request.slot >= 0 && request.slot != *active) {
      return Fail("character save requested for a different slot");
    }
    request.slot = *active;
  }
  if (!record->empty()) return true;

  const auto offline = cv::IsOffline(game_thread);
  if (!offline) return std::unexpected(offline.error());
  if (!*offline) return true;
  const auto written = Store(game_thread, state, request.slot, archipelago::SaveBinding::Create());
  if (!written) return std::unexpected(written.error());
  gml::mod::CurrentHost().Info("character binding: first snapshot slot {}", request.slot);
  return true;
}

Result<void> Load(ue::GameThread game_thread, Saves& state, int32_t slot) {
  const auto record = cv::ReadSaveRecord(game_thread);
  if (!record) return std::unexpected(record.error());
  const auto decoded = cv::DecodeSaveRecord(slot, *record);
  if (!decoded) return std::unexpected(decoded.error());

  const auto binding = *decoded ? archipelago::SaveBinding::Decode(**decoded)
                                : std::optional(archipelago::SaveBinding::Create());
  if (!binding || binding->save_id.empty()) return Fail("invalid Archipelago binding");

  if (!*decoded) {
    const auto written = Store(game_thread, state, slot, *binding);
    if (!written) return written;
  }
  state.client->LoadSave(*binding);
  state.slot = slot;
  gml::mod::CurrentHost().Info("character binding: {} slot {} ({} bytes)",
                               *decoded ? "restored" : "created", slot, binding->Encode().size());
  return {};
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
  state.client = std::make_unique<archipelago::Client>(std::move(config));
  cv::Subscribe(&OnFlow);
  return {};
}

void Stop() {
  cv::Unsubscribe(&OnFlow);
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  if (!state.client) return;
  state.client.reset();
}

static Result<void> LoadInField(ue::GameThread game_thread, Saves& state) {
  state.attempted = true;
  const auto offline = cv::IsOffline(game_thread);
  if (!offline) return std::unexpected(offline.error());
  if (!*offline) return {};
  const auto slot = cv::CharacterSlot(game_thread);
  if (!slot) return std::unexpected(slot.error());
  return Load(game_thread, state, *slot);
}

static ue::Step LoadOnGameThread(ue::GameThread game_thread) {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  state.loading_queued = false;
  if (state.client && !state.attempted) {
    entry::Run("loading character binding", [&]() -> Result<void> {
      const auto field = cv::InFieldNow(game_thread);
      if (!field) return std::unexpected(field.error());
      return *field ? LoadInField(game_thread, state) : Result<void>{};
    });
  }
  return ue::Step::kDone;
}

void OnTick(ue::GameThread game_thread) {
  const bool title = cv::AtTitle(game_thread);
  if (!title && !cv::InField(game_thread)) return;
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  if (!state.client) return;
  if (title) {
    if (!std::exchange(state.at_title, true)) Unload(state, false);
    return;
  }
  state.at_title = false;
  if (state.attempted || state.loading_queued || !cv::SaveHooksInstalled(game_thread)) return;
  const auto queued = ue::QueueOnGameThread("load character binding", &LoadOnGameThread);
  state.loading_queued = queued.has_value();
}

Result<bool> BeforeSave(ue::GameThread game_thread, cv::SaveRequest request) {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  if (!state.client || !cv::SaveHooksInstalled(game_thread)) return true;
  if (state.snapshot_blocked && !state.applying) {
    return Fail("character save blocked after a binding failure");
  }
  if (state.preparing) return false;
  if (!state.slot) return BeforeAttachment(game_thread, state, request);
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
