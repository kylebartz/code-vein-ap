// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/progress.h"

#include <algorithm>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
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

#ifdef CVAP_DEV
struct ProgressCommandTypes {
  ue::Declarations group{"progress commands"};

  // MainProgress symbols are evaluated by the game, outside BoolMap (research/progress-flags.md).
  struct AppSaveManager : ue::Bind {
    explicit AppSaveManager(ue::Declarations& g) : Bind(g, "AppSaveManager") {}
    ue::StaticFunction<bool(ue::FString, ue::Object)> check_progress{
        *this, "CheckGameProgress", {"Symbol", "WorldContextObject"}};
  } save_manager{group};

  // A BlueprintNativeEvent whose native implementation is empty (research/engine.md,
  // "Hooking a member function"). Call through ProcessEvent to run the override.
  struct ScenarioProgressLoader : ue::Bind {
    explicit ScenarioProgressLoader(ue::Declarations& g) : Bind(g, "ScenarioProgressLoader") {}
    ue::MemberFunction<void()> reload_progress{*this, "ReloadProgress", {}};
  } loader{group};

  struct World : ue::Bind {
    explicit World(ue::Declarations& g) : Bind(g, "World") {}
    ue::Field<ue::TArray<ue::Object>> levels{*this, "Levels"};
  } world{group};
};

ProgressCommandTypes& ProgressCommands() {
  static auto& types = *new ProgressCommandTypes;
  return types;
}
#endif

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

bool ProgressWritesPending(ue::GameThread game_thread) {
  return TheJournal().WritesPending(game_thread);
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

#ifdef CVAP_DEV
ue::Declarations& ProgressCommandDeclarations() { return ProgressCommands().group; }

Result<void> SetFlag(ue::GameThread game_thread, std::string_view symbol, bool value) {
  if (const Result<void> offline = RequireOfflineField(game_thread); !offline) return offline;
  const ProgressCommandTypes& commands = ProgressCommands();
  if (const Result<void> ready = commands.group.Ready(); !ready) return ready;
  const Result<ProgressFlags> flags = ProgressFlags::Find(game_thread);
  if (!flags) return std::unexpected(flags.error());
  if (!*flags) return Fail("there is no progress flag table");

  const Result<ue::Object> instance = GameInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  const std::u16string key(symbol.begin(), symbol.end());  // Game progress symbols are ASCII.
  const auto& check = commands.save_manager.check_progress;

  // CheckGameProgress reports false for unset and unknown symbols alike. An already-clear
  // boolean is identifiable in the table; an unset story symbol is indistinguishable from a typo.
  if (!value && !check.Call(game_thread, key, *instance) &&
      !std::ranges::any_of(flags->Bools(), [&](const auto& flag) { return flag.key.Is(key); })) {
    return Fail(std::format("progress symbol {} is unset or unknown", symbol));
  }

  Types().save_manager.set_game_progress.Call(game_thread, key, *instance, value);
  if (check.Call(game_thread, key, *instance) != value) {
    return Fail(std::format("the game did not set {} to {}", symbol, value));
  }
  return {};
}

Result<int> ReloadProgress(ue::GameThread game_thread) {
  if (const Result<void> offline = RequireOfflineField(game_thread); !offline) {
    return std::unexpected(offline.error());
  }
  const ProgressCommandTypes& types = ProgressCommands();
  if (const Result<void> ready = types.group.Ready(); !ready) {
    return std::unexpected(ready.error());
  }

  const Result<ue::Object> world = GameWorld(game_thread);
  if (!world) return std::unexpected(world.error());
  if (!types.world.Is(*world)) return Fail("there is no active world");
  const ue::TArray<ue::Object> levels = types.world.levels.Read(*world);

  // std-exception: performance -- explicit dev command, like classes and dump; loaders are
  // streamed with their levels, so resolve once per request and recheck before each call.
  std::vector<std::pair<int, ue::Object>> loaders;
  ue::ForEachObject(game_thread, [&](ue::Object object) {
    if (types.loader.Is(object) && std::ranges::find(levels, ue::Outer(object)) != levels.end()) {
      loaders.emplace_back(ue::ObjectIndex(object), object);
    }
    return true;
  });

  int reloaded = 0;
  for (const auto& [index, loader] : loaders) {
    if (const ue::Object object = ue::StillAt(game_thread, index, loader)) {
      const Result<bool> ran = types.loader.reload_progress.CallOverride(game_thread, object);
      if (!ran) return std::unexpected(ran.error());
      if (*ran) ++reloaded;
    }
  }
  return reloaded;
}
#endif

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
