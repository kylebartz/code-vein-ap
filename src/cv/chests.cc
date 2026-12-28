// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/chests.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"
#ifdef CVAP_DEV
#include "cv/approach.h"
#endif
#include "cv/events.h"
#include "cv/flag_copy.h"
#include "cv/flow.h"
#include "cv/modules.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/hook.h"
#include "ue/ue.h"

namespace cvap::cv {

// The byte enum on ChestBase and its state RPC (research/chests.md).
enum class ChestState : uint8_t { kWait = 0, kOpening = 1, kOpened = 2 };
}  // namespace cvap::cv

template <>
struct cvap::ue::GameEnum<cvap::cv::ChestState> {
  using E = cvap::cv::ChestState;
  static constexpr std::string_view kName = "EFieldTriggerChestState";
  static constexpr std::array<EnumValueName<E>, 3> kValues = {{
      {E::kWait, "Wait"},
      {E::kOpening, "Opening"},
      {E::kOpened, "Opened"},
  }};
};

namespace cvap::cv {

// The state is declared on ChestBase, the contents and spawning body on ItemChestBase
// (research/chests.md).
struct ChestTypes {
  ue::Declarations group{"chests"};

  struct DropItemInfo : ue::Bind {
    static constexpr std::string_view kName = "STR_DropItemInfo";
    explicit DropItemInfo(ue::Declarations& g) : Bind(g, kName, Kind::kStruct) {}
    ue::Field<ue::Object> item_article{*this, "ItemArticle"};
    ue::Field<int32_t> item_count{*this, "ItemCount"};
    ue::Field<int32_t> grind{*this, "Grind"};
  } drop{group};

  struct ChestBase : ue::Bind {
    explicit ChestBase(ue::Declarations& g) : Bind(g, "ChestBase") {}
    ue::Field<ChestState> state{*this, "ChestState"};
    ue::Field<ue::FString> hold_name{*this, "HoldStateFlagName"};
    ue::MemberFunction<void(ChestState)> server_set_state{
        *this, "Server_SetChestState", {"InState"}};
  } chest{group};

  struct ItemChestBase : ue::Bind {
    explicit ItemChestBase(ue::Declarations& g) : Bind(g, "ItemChestBase") {}
    ue::Field<ue::TArray<ue::StructRef<DropItemInfo>>> contents{*this, "SpawnItemInfos"};
    ue::MemberFunction<bool()> spawn_contents{*this, "SpawnContents", {}};
  } item_chest{group};
};

static ChestTypes& Types() {
  static auto& types = *new ChestTypes;
  return types;
}

// A candidate is recorded before the native setter changes the state. Only Opening -> Opened
// represents play; restoring a saved chest takes Wait -> Opened (research/chests.md).
struct ChestOpening {
  memory::Address actor = 0;
  int slot = 0;
  bool award_withheld = false;
};

struct ChestBatch {
  std::array<ChestOpening, 64> openings{};
  std::size_t size = 0;
  uint64_t tick = 0;
  uint64_t save = 0;
};

// Hooks may still finish after the host stops the queue. The observer only touches its
// game-thread buffer, which the shutdown thread never resets (docs/standards/hot-reload.md).
static constinit thread_local ChestBatch recorded;
static constinit thread_local int dropped_openings = 0;

// The flag subscriber appends only to ticks with an outstanding chest batch.
struct ChestObservations {
  std::unordered_map<uint64_t, std::vector<FlagSet>> flags;
  uint64_t save = 0;
};

static ChestObservations& Observations() {
  static auto& observations = *new ChestObservations;
  return observations;
}

// The replaced chest's award, armed by its own Opening -> Opened (research/chests.md, "Award
// call"). In the game the setter's call contains SpawnContents, the spawned contents actor's
// release and its one award, in that order, before it returns; nothing else in that call reaches
// the award function (static). Each step checks the one before it and the tick, and any other
// item release or opening disarms it, so the award withheld is the first one after the contents
// actor's own release. The game thread's state, touched only by its hooks.
struct ArmedAward {
  enum class Stage : uint8_t { kNone, kOpened, kContents };
  Stage stage = Stage::kNone;
  uint64_t tick = 0;
  memory::Address chest = 0;
  memory::Address article = 0;
  int32_t count = 0;
  int32_t grind = 0;
  memory::Address contents = 0;
  memory::Address character = 0;
};
static constinit thread_local ArmedAward armed;

// Set by the AP layer on the game thread; read by the state hook on it.
static constinit std::optional<ReplacedChest> replaced;

static bool IsReplaced(ue::Object actor) {
  if (!replaced) return false;
  const ue::Object world = ue::Outer(ue::Outer(actor));
  return ue::ObjectName(actor) == replaced->actor && ue::ObjectName(world) == replaced->level;
}

// Arms only for the replaced chest with exactly one contents row with an article.
static void ArmAward(ue::Object actor, uint64_t tick) {
  armed = {};
  if (!IsReplaced(actor)) return;
  const auto contents = Types().item_chest.contents.Read(actor);
  if (contents.Num() != 1) return;
  const auto& drop = Types().drop;
  const ue::Object article = drop.item_article.Read(contents[0]);
  if (!article) return;
  armed = {.stage = ArmedAward::Stage::kOpened,
           .tick = tick,
           .chest = actor.Address(),
           .article = article.Address(),
           .count = drop.item_count.Read(contents[0]),
           .grind = drop.grind.Read(contents[0]),
           .contents = 0,
           .character = 0};
}

static void RecordOpening(ue::Object actor, ChestState state) {
  if (state != ChestState::kOpened || !ue::IsGameThread() ||
      Types().chest.state.Read(actor) != ChestState::kOpening) {
    return;
  }
  if (recorded.size == recorded.openings.size()) {
    ++dropped_openings;
    armed = {};
    return;
  }
  recorded.openings.at(recorded.size++) = {
      .actor = actor.Address(), .slot = ue::ObjectIndex(actor), .award_withheld = false};
  recorded.tick = ue::TickCount();
  if (Types().item_chest.Is(actor)) {
    ArmAward(actor, recorded.tick);
  } else {
    armed = {};
  }
}

bool ChestAwardArmed() { return armed.stage != ArmedAward::Stage::kNone; }

void NoteChestContentsInput(ue::Object actor, ue::Object character, bool chest_contents,
                            ue::Object article, int32_t count) {
  if (!ChestAwardArmed() || !ue::IsGameThread()) return;
  const bool own = armed.stage == ArmedAward::Stage::kOpened && armed.tick == ue::TickCount() &&
                   chest_contents && character && article.Address() == armed.article &&
                   count == armed.count;
  if (!own) {
    armed = {};
    return;
  }
  armed.stage = ArmedAward::Stage::kContents;
  armed.contents = actor.Address();
  armed.character = character.Address();
}

bool AllowAward(ue::Object target, ue::Object article, int32_t count, int32_t grind) noexcept {
  if (armed.stage != ArmedAward::Stage::kContents || !ue::IsGameThread()) return true;
  const ArmedAward award = std::exchange(armed, {});
  if (award.tick != ue::TickCount() || target.Address() != award.character ||
      article.Address() != award.article || count != award.count || grind != award.grind) {
    return true;
  }
  for (std::size_t i = 0; i < recorded.size; ++i) {
    ChestOpening& opening = recorded.openings.at(i);
    if (opening.actor == award.chest) opening.award_withheld = true;
  }
  return false;
}

void SetReplacedChest(ue::GameThread game_thread, std::optional<ReplacedChest> chest) {
  game_thread.Check();
  replaced = chest;
  armed = {};
}

using ChestStateHook =
    ue::NativeHook<decltype(ChestTypes::ChestBase::server_set_state), &RecordOpening>;

static void ObserveChestFlags(ue::GameThread /*game_thread*/, const Event& event) {
  ChestObservations& observations = Observations();
  if (std::holds_alternative<SaveLoaded>(event.data) ||
      std::holds_alternative<SaveUnloaded>(event.data) ||
      std::holds_alternative<NewGame>(event.data)) {
    ++observations.save;
    recorded.size = 0;
    replaced.reset();
    armed = {};
    return;
  }
  const auto* flag = std::get_if<FlagSet>(&event.data);
  if (flag == nullptr) return;
  const auto entry = observations.flags.find(event.tick);
  if (entry != observations.flags.end()) entry->second.push_back(*flag);
}

static ChestOpened DescribeChest(ue::GameThread game_thread, ue::Object actor) {
  // The outer of the level is the world named after the authored map (research/chests.md).
  const ue::Object world = ue::Outer(ue::Outer(actor));
  const std::u16string hold_name = Types().chest.hold_name.Read(actor).Wide();
  return {.actor = ue::ObjectName(actor),
          .level = ue::ObjectName(world),
          .package = ue::ObjectName(ue::Outer(world)),
          .hold_name = ue::ToUtf8(hold_name),
          .hold_value = ReadTriggerHold(game_thread, actor, hold_name),
          .contents = {},
          .flags = {}};
}

#ifdef CVAP_DEV
std::optional<PlacementState> ChestPlacement(ue::GameThread game_thread, ue::Object actor) {
  const auto& types = Types();
  if (!types.group.Ready() || !types.chest.Is(actor)) return std::nullopt;
  const std::u16string name = types.chest.hold_name.Read(actor).Wide();
  const ChestState state = types.chest.state.Read(actor);
  return ChestPlacementState(ReadTriggerHold(game_thread, actor, name),
                             state == ChestState::kOpening, state == ChestState::kOpened);
}
#endif

static ChestContent DescribeContent(ue::StructRef<ChestTypes::DropItemInfo> row) {
  const auto& drop = Types().drop;
  const ue::Object article = drop.item_article.Read(row);
  return {.article = article ? ue::ObjectName(article) : std::string{},
          .count = drop.item_count.Read(row),
          .grind = drop.grind.Read(row)};
}

// Each step reads one chest and at most one contents row. Recheck the object before each step
// in case the queue carried work over a tick and the level streamed out meanwhile.
struct ReadChestBatch {
  ChestBatch batch;
  std::size_t next = 0;
  int row = 0;
  ChestOpened opened;

  ue::Step operator()(ue::GameThread game_thread) {
    auto& observations = Observations();
    const ChestOpening& current = batch.openings.at(next);
    if (batch.save != observations.save || !InField(game_thread)) {
      observations.flags.erase(batch.tick);
      return ue::Step::kDone;
    }
    if (ProgressWritesPending(game_thread)) return ue::Step::kMore;

    const ue::Object actor = ue::StillAt(game_thread, current.slot, ue::Object(current.actor));
    if (actor && Types().item_chest.Is(actor) &&
        Types().chest.state.Read(actor) == ChestState::kOpened &&
        Read(game_thread, actor, current.award_withheld)) {
      return ue::Step::kMore;
    }

    row = 0;
    opened = {};
    if (++next < batch.size) return ue::Step::kMore;
    observations.flags.erase(batch.tick);
    return ue::Step::kDone;
  }

  // True while there are more contents to copy.
  bool Read(ue::GameThread game_thread, ue::Object actor, bool award_withheld) {
    const auto contents = Types().item_chest.contents.Read(actor);
    if (row == 0) opened = DescribeChest(game_thread, actor);
    if (row < contents.Num()) opened.contents.push_back(DescribeContent(contents[row++]));
    if (row < contents.Num()) return true;

    opened.flags = Observations().flags.at(batch.tick);
    opened.award_withheld = award_withheld;
    if (award_withheld) {
      gml::mod::CurrentHost().Info("chests: withheld the game's award of {}", opened.actor);
    }
    Emit(game_thread, {.tick = batch.tick, .data = std::move(opened)});
    return false;
  }
};

ue::Declarations& ChestDeclarations() { return Types().group; }

Result<void> InstallChestHooks(const gml::mod::Host& host) {
  recorded.size = 0;
  dropped_openings = 0;
  armed = {};
  replaced.reset();
  const auto hooked = ChestStateHook::Install(host, Types().chest.server_set_state);
  if (!hooked) return std::unexpected(hooked.error());
  Subscribe(&ObserveChestFlags);
  host.Info("chests: hooked Server_SetChestState at {:016X}", *hooked);
  return {};
}

void OnChestTick(ue::GameThread game_thread) {
  game_thread.Check();
  if (ChestStateHook::Target() == 0) return;
  ChestObservations& observations = Observations();
  // The armed steps all run inside the opening's setter call, so none outlives its tick.
  if (std::exchange(armed, {}).stage != ArmedAward::Stage::kNone) {
    gml::mod::CurrentHost().Error("chests: the replaced chest's opening made no award of its own");
  }
  if (dropped_openings != 0) {
    gml::mod::CurrentHost().Error("chests: dropped {} openings from one tick",
                                  std::exchange(dropped_openings, 0));
  }
  if (recorded.size == 0) return;

  recorded.save = observations.save;
  const auto batch = recorded;
  recorded.size = 0;
  observations.flags.try_emplace(batch.tick);
  if (!ue::QueueOnGameThread("chests: ChestOpened", ReadChestBatch{.batch = batch, .opened = {}})) {
    observations.flags.erase(batch.tick);  // Queue closed for unload.
  }
}

void ForgetChestHooks() {
  Unsubscribe(&ObserveChestFlags);
  Observations() = {};  // The queue was closed and its jobs have stopped.
  ChestStateHook::Forget();
}

Result<ChestFunctions> ResolvedChestFunctions(ue::GameThread game_thread) {
  game_thread.Check();
  if (const auto ready = Types().group.Ready(); !ready) return std::unexpected(ready.error());
  const auto spawn = Types().item_chest.spawn_contents.Implementation();
  if (!spawn) return std::unexpected(spawn.error());
  return ChestFunctions{
      .set_state = ChestStateHook::Target(), .spawn_contents = *spawn, .award = AwardGuardTarget()};
}

Result<void> CallChestStateIdle(ue::GameThread game_thread, int calls) {
  const auto& types = Types();
  if (const auto ready = types.group.Ready(); !ready) return ready;
  const ue::Object chest = types.chest.DefaultObject();
  if (!chest || types.chest.state.Read(chest) != ChestState::kWait) {
    return Fail("the chest default object is missing or its state is not Wait");
  }
  const auto before = ChestStateHook::ObserverTime().Peek().count;
  for (int i = 0; i < calls; ++i) {
    types.chest.server_set_state.Call(game_thread, chest, ChestState::kWait);
  }
  const auto after = ChestStateHook::ObserverTime().Peek().count;
  if (after < before || std::cmp_less(after - before, calls)) {
    return Fail("the chest observer did not see every idle state call");
  }
  return {};
}

}  // namespace cvap::cv
