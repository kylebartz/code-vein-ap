// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/progress.h"

#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string_view>
#include <vector>

#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"
#include "cv/events.h"
#include "cv/flag_copy.h"
#include "cv/flag_journal.h"
#include "cv/flow.h"
#include "cv/instance.h"
#include "cv/modules.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/hook.h"
#include "ue/ue.h"

namespace cvap::cv {

namespace {

// Made on first use and never destroyed (ue/declare.h).
struct ProgressTypes {
  ue::Declarations group{"progress"};

  struct AppGameInstance : ue::Bind {
    explicit AppGameInstance(ue::Declarations& g) : Bind(g, "AppGameInstance") {}
    ue::Field<ue::Object> table{*this, "GameProgressFlagTable"};
  } instance{group};

  struct GameProgressFlagTable : ue::Bind {
    explicit GameProgressFlagTable(ue::Declarations& g) : Bind(g, "GameProgressFlagTable") {}
    ue::Field<ue::TMap<ue::FString, bool>> bool_map{*this, "BoolMap"};
    ue::Field<ue::TMap<ue::FString, int32_t>> val_map{*this, "ValMap"};
  } table{group};

  // The setters the game's logic writes a flag through (research/engine.md, "The progress flags:
  // setters and loads"); a load fills the table through the table's own setters instead.
  struct AppSaveManager : ue::Bind {
    explicit AppSaveManager(ue::Declarations& g) : Bind(g, "AppSaveManager") {}
    ue::StaticFunction<void(ue::FString symbol, ue::Object world_context, bool flag)>
        set_game_progress{*this, "SetGameProgress", {"Symbol", "WorldContextObject", "Flag"}};
    ue::StaticFunction<void(ue::FString symbol, ue::Object world_context, int32_t value)>
        set_game_progress_int{
            *this, "SetGameProgressInt", {"Symbol", "WorldContextObject", "Value"}};
  } save_manager{group};
};

ProgressTypes& Types() {
  static auto& types = *new ProgressTypes;
  return types;
}

// The journal; its observers' side may be called from any thread, the rest on the game thread.
FlagJournal& TheJournal() {
  static auto& journal = *new FlagJournal;
  return journal;
}

void RecordBool(ue::FString symbol, ue::Object /*world_context*/, bool /*flag*/) {
  TheJournal().Record(symbol, FlagMap::kBool, Setter::kSetGameProgress, ue::TickCount());
}
void RecordValue(ue::FString symbol, ue::Object /*world_context*/, int32_t /*value*/) {
  TheJournal().Record(symbol, FlagMap::kValue, Setter::kSetGameProgressInt, ue::TickCount());
}
using SetGameProgressHook =
    ue::NativeHook<decltype(ProgressTypes::AppSaveManager::set_game_progress), &RecordBool>;
using SetGameProgressIntHook =
    ue::NativeHook<decltype(ProgressTypes::AppSaveManager::set_game_progress_int), &RecordValue>;

std::optional<ProgressMaps> FindMaps(ue::GameThread game_thread) {
  const Result<ProgressFlags> flags = ProgressFlags::Find(game_thread);
  if (!flags || !*flags) return std::nullopt;
  return ProgressMaps{.bools = flags->Bools(), .values = flags->Values()};
}

void EmitAll(ue::GameThread game_thread, const std::vector<Event>& events) {
  for (const Event& event : events) Emit(game_thread, event);
}

// The job "progress: writes".
ue::Step CompareRecorded(ue::GameThread game_thread) {
  std::vector<Event> events;
  const ue::Step step =
      TheJournal().CompareWrites(FindMaps(game_thread), InField(game_thread), events);
  EmitAll(game_thread, events);
  return step;
}

// The job "progress: pass".
ue::Step PassTable(ue::GameThread game_thread) {
  std::vector<Event> events;
  const ue::Step step =
      TheJournal().PassStep(FindMaps(game_thread), InField(game_thread), ue::TickCount(), events);
  EmitAll(game_thread, events);
  return step;
}

}  // namespace

ue::Declarations& ProgressDeclarations() { return Types().group; }

Result<void> InstallProgressHooks(const gml::mod::Host& host) {
  const ProgressTypes& types = Types();
  const Result<memory::Address> bools =
      SetGameProgressHook::Install(host, types.save_manager.set_game_progress);
  if (!bools) return std::unexpected(bools.error());
  const Result<memory::Address> values =
      SetGameProgressIntHook::Install(host, types.save_manager.set_game_progress_int);
  if (!values) return std::unexpected(values.error());
  host.Info(
      "progress: hooked AppSaveManager:SetGameProgress's implementation at {:016X}, "
      "SetGameProgressInt's at {:016X}",
      *bools, *values);
  return {};
}

void ForgetProgressHooks() {
  SetGameProgressHook::Forget();
  SetGameProgressIntHook::Forget();
}

void OnProgressTick(ue::GameThread game_thread, const std::optional<FlowChange>& change) {
  // The queue refuses a job only once it is closed (the mod is stopping), and then every job:
  // nothing is left to run them, and nothing to report.
  const FlagJournal::Jobs jobs = TheJournal().OnTick(change, InField(game_thread), ue::TickCount());
  if (jobs.writes && !ue::QueueOnGameThread("progress: writes", &CompareRecorded)) return;
  if (jobs.pass && !ue::QueueOnGameThread("progress: pass", &PassTable)) return;
}

Result<ProgressFlags> ProgressFlags::Find(ue::GameThread game_thread) {
  const ProgressTypes& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) {
    return std::unexpected(ready.error());
  }
  const Result<ue::Object> instance = GameInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  if (!*instance) return ProgressFlags();
  return ProgressFlags(types.instance.table.Read(*instance));
}

ue::TMap<ue::FString, bool> ProgressFlags::Bools() const {
  return Types().table.bool_map.Read(table_);
}

ue::TMap<ue::FString, int32_t> ProgressFlags::Values() const {
  return Types().table.val_map.Read(table_);
}

FlagWrites SeenFlagWrites(ue::GameThread game_thread) {
  game_thread.Check();
  FlagWrites seen = TheJournal().Seen();
  seen.set_game_progress = SetGameProgressHook::Target();
  seen.set_game_progress_int = SetGameProgressIntHook::Target();
  return seen;
}

Result<void> RewriteFlag(ue::GameThread game_thread, FlagMap map, std::u16string_view symbol,
                         int times) {
  const Result<ue::Object> instance = GameInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  const std::optional<ProgressMaps> maps = FindMaps(game_thread);
  if (!maps) return Fail("there is no progress flag table");
  const ProgressTypes& types = Types();
  if (map == FlagMap::kBool) {
    for (const auto& [key, flag] : maps->bools) {
      if (!key.Is(symbol)) continue;
      for (int i = 0; i < times; ++i) {
        types.save_manager.set_game_progress.Call(game_thread, symbol, *instance, flag);
      }
      return {};
    }
  } else {
    for (const auto& [key, value] : maps->values) {
      if (!key.Is(symbol)) continue;
      for (int i = 0; i < times; ++i) {
        types.save_manager.set_game_progress_int.Call(game_thread, symbol, *instance, value);
      }
      return {};
    }
  }
  return Fail(std::format("the table has no flag {}", ue::ToUtf8(symbol)));
}

}  // namespace cvap::cv
