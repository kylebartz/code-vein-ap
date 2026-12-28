// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/progress.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gml/mod.h"

#include "base/entry.h"
#include "base/error.h"
#include "base/memory.h"
#include "base/timing.h"
#include "cv/events.h"
#include "cv/flag_copy.h"
#include "cv/flag_journal.h"
#include "cv/flow.h"
#include "cv/instance.h"
#include "cv/modules.h"
#include "cv/save.h"
#include "cv/save_record.h"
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
    ue::Field<ue::Object> save_manager{*this, "SaveManager"};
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
    // MainProgress symbols are evaluated by the game, outside BoolMap
    // (research/progress-flags.md).
    ue::StaticFunction<bool(ue::FString, ue::Object)> check_progress{
        *this, "CheckGameProgress", {"Symbol", "WorldContextObject"}};
    // Both character writers acquire gameplay state before running the file writer (save.md).
    ue::StaticFunction<void(ue::Object, int32_t)> save{
        *this, "Save", {"WorldContextObject", "SlotId"}};
    ue::StaticFunction<void(ue::Object, int32_t)> save_async{
        *this, "SaveASync", {"WorldContextObject", "SlotId"}};
  } save_manager{group};
};

#ifdef CVAP_DEV
struct ProgressCommandTypes {
  ue::Declarations group{"progress commands"};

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

// Configured before the game thread starts. Shutdown clears it after stopping the queue.
std::atomic<BeforeSave> before_save = nullptr;
std::atomic<bool> save_hooks_installed = false;
SaveSlotReader read_slot = nullptr;
SaveTaskReader read_save_task = nullptr;
thread_local unsigned async_save_depth = 0;
thread_local uint64_t armed_attempt = 0;
thread_local uint64_t published_attempt = 0;
timing::Timing character_save_start_time{std::chrono::microseconds(10)};

// std-exception: performance -- both writers capture state during the native call. Preparing
// the binding on a later tick would miss that capture, including the async writer's. The guard
// compares the latest client binding with the current table under the save-specific budget.
[[nodiscard]] Result<SavePreparation> PrepareSave(SaveRequest request) {
  const auto prepare = before_save.load();
  if (prepare == nullptr) return SavePreparation{};
  const auto game_thread = ue::GameThread::Current();
  if (!game_thread) return Fail("character save requested off the game thread");
  return prepare(*game_thread, request);
}

// A reflected replay can tell whether its native guard entered, deferred or rejected it.
thread_local std::optional<Result<bool>>* save_outcome = nullptr;

class CaptureSave {
 public:
  explicit CaptureSave(std::optional<Result<bool>>& outcome)
      : previous_(std::exchange(save_outcome, &outcome)) {}
  CaptureSave(const CaptureSave&) = delete;
  CaptureSave& operator=(const CaptureSave&) = delete;
  CaptureSave(CaptureSave&&) = delete;
  CaptureSave& operator=(CaptureSave&&) = delete;
  ~CaptureSave() { save_outcome = previous_; }

 private:
  std::optional<Result<bool>>* previous_;
};

[[nodiscard]] Result<bool> GuardSave(SaveRequest request, uint64_t& attempt) {
  auto* outcome = save_outcome;
  auto prepared = PrepareSave(request);
  if (prepared) attempt = prepared->attempt;
  Result<bool> decision =
      std::move(prepared).transform([](SavePreparation value) { return value.run; });
  if (outcome == nullptr) return decision;
  const bool allowed = decision.value_or(false);
  outcome->emplace(std::move(decision));
  return allowed;
}

[[nodiscard]] Result<bool> BeforeSyncSave(ue::Object /*context*/, int32_t slot) {
  uint64_t ignored_attempt = 0;
  return GuardSave({.slot = slot, .async = false}, ignored_attempt);
}
[[nodiscard]] Result<bool> BeforeAsyncSave(ue::Object /*context*/, int32_t slot) {
  uint64_t attempt = 0;
  const auto allowed = GuardSave({.slot = slot, .async = true}, attempt);
  if (!allowed.value_or(false)) return allowed;
  armed_attempt = 0;
  if (++async_save_depth != 1 || attempt == 0 || read_save_task == nullptr) return allowed;
  entry::Run("observing character save before task publication", [&]() -> Result<void> {
    const auto pending = read_save_task();
    if (!pending) return std::unexpected(pending.error());
    if (!*pending) armed_attempt = attempt;
    return {};
  });
  return allowed;
}

[[nodiscard]] Result<void> AfterAsyncSave(ue::Object /*context*/, int32_t /*slot*/) {
  const timing::Scope measured(character_save_start_time);
  if (--async_save_depth != 0) return {};
  const auto attempt = std::exchange(armed_attempt, 0);
  if (attempt == 0) return {};
  const auto pending = read_save_task();
  if (!pending) return std::unexpected(pending.error());
  if (*pending) published_attempt = attempt;
  return {};
}

using SaveHook =
    ue::NativeHook<decltype(ProgressTypes::AppSaveManager::save), &BeforeSyncSave, false, true>;
using AsyncSaveHook = ue::NativeHook<decltype(ProgressTypes::AppSaveManager::save_async),
                                     &BeforeAsyncSave, false, true, &AfterAsyncSave>;

Result<void> InstallSaveGuards(const gml::mod::Host& host) {
  const auto sync = SaveHook::Install(host, Types().save_manager.save);
  if (!sync) return std::unexpected(sync.error());
  const auto async = AsyncSaveHook::Install(host, Types().save_manager.save_async);
  if (!async) return std::unexpected(async.error());
  host.Info("character saves: hooked Save at {:016X} and SaveASync at {:016X}", *sync, *async);
  timing::Register("hook AppSaveManager:SaveASync task publication", &character_save_start_time);
  save_hooks_installed = true;
  return {};
}

ue::Step InstallSaveHooks(ue::GameThread /*game_thread*/) {
  entry::Run("character save hooks", [] { return InstallSaveGuards(gml::mod::CurrentHost()); });
  return ue::Step::kDone;
}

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

void ConfigureSave(SaveSlotReader slot_reader, BeforeSave prepare, SaveTaskReader task_reader) {
  read_save_task = task_reader;
  read_slot = slot_reader;
  before_save = prepare;
}

Result<void> ScheduleSaveHooks() {
  if (before_save.load() == nullptr) return {};
  return ue::QueueOnGameThread("character save hooks", &InstallSaveHooks);
}

bool SaveHooksInstalled(ue::GameThread game_thread) {
  game_thread.Check();
  return save_hooks_installed;
}

uint64_t TakePublishedSaveAttempt(ue::GameThread game_thread) {
  game_thread.Check();
  return std::exchange(published_attempt, 0);
}

#ifdef CVAP_DEV
Result<void> CallSaveTaskObserverIdle(ue::GameThread game_thread, int calls) {
  if (!SaveHooksInstalled(game_thread) || read_save_task == nullptr) {
    return Fail("character save hooks are unavailable");
  }
  const auto pending = read_save_task();
  if (!pending) return std::unexpected(pending.error());
  if (*pending) return Fail("character save task is still running");
  // Only the game thread can start the task. Measure the observer with no native save.
  for (int i = 0; i < calls; ++i) {
    async_save_depth = 1;
    armed_attempt = 1;
    const auto observed = AfterAsyncSave({}, -1);
    if (!observed) return observed;
  }
  return {};
}
#endif

void ForgetSaveHooks() {
  before_save = nullptr;
  save_hooks_installed = false;
  SaveHook::Forget();
  AsyncSaveHook::Forget();
}

Result<bool> RequestCharacterSave(ue::GameThread game_thread, SaveRequest request) {
  const auto instance = GameInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  if (!*instance) return Fail("there is no game instance for the save");
  std::optional<Result<bool>> outcome;
  const CaptureSave capture(outcome);
  const auto& saves = Types().save_manager;
  (request.async ? saves.save_async : saves.save).Call(game_thread, *instance, request.slot);
  if (!outcome) return Fail("character save did not enter the native guard");
  return std::move(*outcome);
}

Result<int32_t> CharacterSlot(ue::GameThread game_thread) {
  const auto instance = GameInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  const auto ready = ProgressDeclarations().Ready();
  if (!ready) return std::unexpected(ready.error());
  if (!*instance || read_slot == nullptr) return Fail("character save manager is unavailable");

  const auto manager = Types().instance.save_manager.Read(*instance);
  if (!Types().save_manager.Is(manager)) return Fail("character save manager is unavailable");
  return read_slot(manager.Address());
}

Result<SaveRecord> ReadSaveRecord(ue::GameThread game_thread) {
  const auto flags = ProgressFlags::Find(game_thread);
  if (!flags) return std::unexpected(flags.error());
  if (!*flags) return Fail("there is no progress flag table");

  SaveRecord record;
  std::array<char16_t, kSaveRecordPrefix.size()> prefix{};
  for (const auto& [key, value] : flags->Values()) {
    if (key.Copy(prefix) < static_cast<int>(prefix.size()) ||
        std::u16string_view(prefix.data(), prefix.size()) != kSaveRecordPrefix) {
      continue;
    }
    if (!record.emplace(key.Wide(), value).second) return Fail("duplicate character binding key");
    if (record.size() > (kSaveRecordLimit / 4) + 3) return Fail("too many character binding keys");
  }
  return record;
}

Result<void> InvalidateSaveRecord(ue::GameThread game_thread) {
  const auto instance = GameInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  if (!*instance) return Fail("there is no game instance for the binding");
  Types().save_manager.set_game_progress_int.Call(game_thread, kSaveRecordLength, *instance,
                                                  kInvalidatedSaveRecordLength);

  const auto record = ReadSaveRecord(game_thread);
  if (!record) return std::unexpected(record.error());
  if (!IsInvalidatedSaveRecord(*record)) {
    return Fail("the progress table did not invalidate the character binding");
  }
  return {};
}

Result<void> WriteSaveRecord(ue::GameThread game_thread, const SaveRecord& record) {
  const auto instance = GameInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  if (!*instance) return Fail("there is no game instance for the binding");

  const auto before = ReadSaveRecord(game_thread);
  if (!before) return std::unexpected(before.error());
  const auto matches = [](const auto& table, const auto& entry) {
    const auto actual = table.find(entry.first);
    return actual != table.end() && *actual == entry;
  };
  const bool unchanged =
      std::ranges::all_of(record, [&](const auto& entry) { return matches(*before, entry); });
  if (unchanged) {
    return {};
  }

  const auto length = record.find(kSaveRecordLength);
  if (length == record.end()) return Fail("the character binding write has no length");
  const Result<void> invalidated = InvalidateSaveRecord(game_thread);
  if (!invalidated) return invalidated;
  const auto& set = Types().save_manager.set_game_progress_int;
  for (const auto& entry : record) {
    if (entry.first == kSaveRecordLength || matches(*before, entry)) continue;
    set.Call(game_thread, entry.first, *instance, entry.second);
  }

  const auto after = ReadSaveRecord(game_thread);
  if (!after) return std::unexpected(after.error());
  for (const auto& entry : record) {
    if (entry.first == kSaveRecordLength || matches(*after, entry)) continue;
    return Fail("the progress table did not store the character binding");
  }
  set.Call(game_thread, kSaveRecordLength, *instance, length->second);
  const auto written = ReadSaveRecord(game_thread);
  if (!written) return std::unexpected(written.error());
  if (!matches(*written, *length)) return Fail("the progress table did not commit the binding");
  return {};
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

Result<bool> CheckProgress(ue::GameThread game_thread, ue::Object instance,
                           std::u16string_view symbol) {
  const ProgressTypes& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) {
    return std::unexpected(ready.error());
  }
  return types.save_manager.check_progress.Call(game_thread, symbol, instance);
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
  const auto& check = Types().save_manager.check_progress;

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

Result<bool> CheckFlag(ue::GameThread game_thread, std::string_view symbol) {
  if (const Result<void> offline = RequireOfflineField(game_thread); !offline) {
    return std::unexpected(offline.error());
  }
  const Result<ue::Object> instance = GameInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  const std::u16string key(symbol.begin(), symbol.end());  // Game progress symbols are ASCII.
  return CheckProgress(game_thread, *instance, key);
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
