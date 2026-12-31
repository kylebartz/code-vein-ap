// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/chests.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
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
#include "base/timing.h"
#ifdef CVAP_DEV
#include "cv/approach.h"
#endif
#include "cv/events.h"
#include "cv/field_trigger.h"
#include "cv/flag_copy.h"
#include "cv/flow.h"
#include "cv/modules.h"
#include "cv/pickups.h"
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

// The item chest's input, its own group: without it no chest can be refused before it opens, so
// none is replaced, while the openings are still observed (research/chests.md, "Opening and
// cancellation"). The Blueprint chests don't override the native event: the sampled chest's input
// reached FieldTriggerBase:ProcessInputButtonEvent.
struct ChestInputTypes {
  ue::Declarations group{"chest input"};

  struct ItemChestBase : ue::Bind {
    explicit ItemChestBase(ue::Declarations& g) : Bind(g, "ItemChestBase") {}
    ue::MemberFunction<FieldTriggerBindingState(FieldTriggerInputType input_type,
                                                ue::Object inputter, bool bound_trigger)>
        process_input_button_event{
            *this, "ProcessInputButtonEvent", {"InputType", "Inputter", "bBoundTrigger"}};
  } item_chest{group};
};

static ChestInputTypes& InputTypes() {
  static auto& types = *new ChestInputTypes;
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

// Set by the AP layer on the game thread; read by the input hook on it.
static constinit ChestRules rules;

// The ruled chest's release that its rule replaced. The release commits the opening, which
// follows tens of ticks later (research/chests.md, "Opening and cancellation"), so the opening
// keeps the rule its release had: a rule changed meanwhile neither gives the game's award of an
// accepted opening nor withholds one released under another rule. The game thread's state.
struct AcceptedOpening {
  memory::Address actor = 0;
  int slot = 0;
};
static constinit thread_local std::array<AcceptedOpening, rules.size()> accepted;

static AcceptedOpening* AcceptedFor(ue::Object actor) {
  for (auto& opening : accepted) {
    if (opening.actor == actor.Address() && opening.slot == ue::ObjectIndex(actor)) {
      return &opening;
    }
  }
  return nullptr;
}

// The last refused opening, for the tick's log.
struct RefusedOpening {
  memory::Address actor = 0;
  int slot = 0;
  uint64_t tick = 0;
};
static constinit thread_local RefusedOpening refused;

// CallChestInputIdle's observer times, judged as a hook's (docs/standards/performance.md).
static timing::Timing accepted_cold_time{std::chrono::microseconds(10)};

// Whether `actor` is the rule's chest, by the pickup input's name comparison (no copy, within its
// observer budget: docs/standards/performance.md); nothing if a name can't be read.
static std::optional<bool> IsRuled(ue::Object actor, const GroundRule& chest) {
  const std::optional<bool> in_level =
      IsPlacementName(ue::NameOf(ue::Outer(ue::Outer(actor))), chest.level);  // level -> world
  if (in_level != true) return in_level;
  return IsPlacementName(ue::NameOf(actor), chest.actor);
}

// The input override may also serve other triggers. Only a ruled item chest
// can reserve its own award or turn the release into the game's cancel.
static void RecordChestInput(ue::Object actor, FieldTriggerInputType& input_type,
                             ue::Object& character, bool& /*bound_trigger*/) {
  if (!ue::IsGameThread() || !character ||
      (input_type != FieldTriggerInputType::kReleaseDecide &&
       input_type != FieldTriggerInputType::kForce) ||
      !Types().item_chest.Is(actor)) {
    return;
  }

  for (std::size_t i = 0; i < rules.size(); ++i) {
    const auto& rule = rules.at(i);
    if (!rule || IsRuled(actor, *rule) != true) continue;

    auto& opening = accepted.at(i);
    opening = {};
    if (rule->award == GroundAward::kRefuse) {
      input_type = FieldTriggerInputType::kReleaseCancel;
      NoteRefusal(rule->reason);
      refused = {.actor = actor.Address(), .slot = ue::ObjectIndex(actor), .tick = ue::TickCount()};
    } else if (rule->award == GroundAward::kReplace &&
               Types().chest.state.Read(actor) == ChestState::kWait) {
      opening = {.actor = actor.Address(), .slot = ue::ObjectIndex(actor)};
    }
    return;
  }
}

// Arms only for the accepted chest with exactly one contents row with an article.
static void ArmAward(ue::Object actor, uint64_t tick) {
  armed = {};
  auto* opening = AcceptedFor(actor);
  if (opening == nullptr) return;
  *opening = {};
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

std::optional<TriggerUse> ChestUse(ue::GameThread game_thread, ue::Object actor) {
  const ChestTypes& types = Types();
  if (!types.group.Ready() || !types.item_chest.Is(actor)) return std::nullopt;
  const std::optional<bool> held =
      ReadTriggerHold(game_thread, actor, types.chest.hold_name.Read(actor).Wide());
  if (!held) return std::nullopt;
  const ChestState state = types.chest.state.Read(actor);
  if (*held || state == ChestState::kOpened) return TriggerUse::kDone;
  // An accepted release reads Wait until its opening begins (research/chests.md, "Opening and
  // cancellation").
  const bool accepting = AcceptedFor(actor) != nullptr;
  return state != ChestState::kWait || accepting ? TriggerUse::kBusy : TriggerUse::kIdle;
}

void SetChestRules(ue::GameThread game_thread, const ChestRules& rules_now) {
  game_thread.Check();
  rules = rules_now;
}

using ChestStateHook =
    ue::NativeHook<decltype(ChestTypes::ChestBase::server_set_state), &RecordOpening>;
using ChestInputHook =
    ue::RewritingNativeHook<decltype(ChestInputTypes::ItemChestBase::process_input_button_event),
                            &RecordChestInput>;

static void ObserveChestFlags(ue::GameThread /*game_thread*/, const Event& event) {
  ChestObservations& observations = Observations();
  if (std::holds_alternative<SaveLoaded>(event.data) ||
      std::holds_alternative<SaveUnloaded>(event.data) ||
      std::holds_alternative<NewGame>(event.data)) {
    ++observations.save;
    recorded.size = 0;
    rules = {};
    accepted = {};
    refused = {};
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
ue::Declarations& ChestInputDeclarations() { return InputTypes().group; }

Result<void> InstallChestHooks(const gml::mod::Host& host) {
  recorded.size = 0;
  dropped_openings = 0;
  armed = {};
  rules = {};
  accepted = {};
  refused = {};
  const auto hooked = ChestStateHook::Install(host, Types().chest.server_set_state);
  if (!hooked) return std::unexpected(hooked.error());
  Subscribe(&ObserveChestFlags);
  host.Info("chests: hooked Server_SetChestState at {:016X}", *hooked);
  return {};
}

Result<void> InstallChestInputHook(const gml::mod::Host& host) {
  const auto& declaration = InputTypes().item_chest.process_input_button_event;
  const auto target = declaration.Implementation();
  if (!target) return std::unexpected(target.error());
  // A body another hook owns would run both observers on every call to it, the pickup input's on
  // an object that isn't an item, so it is never hooked twice.
  const PickupHooks pickups = SeenPickupHooks();
  const std::array owned{pickups.input, pickups.hold, ChestStateHook::Target(), AwardGuardTarget()};
  if (std::ranges::contains(owned, *target)) {
    return Fail(std::format("{}'s implementation at {:016X} is already hooked",
                            declaration.FullName(), *target));
  }
  const auto hooked = ChestInputHook::Install(host, declaration);
  if (!hooked) return std::unexpected(hooked.error());
  timing::Register(
      "hook ItemChestBase:ProcessInputButtonEvent, accepted releases, names compared in place",
      &accepted_cold_time);
  host.Info("chests: hooked the item chest's input at {:016X}", *hooked);
  return {};
}

static void LogRefused(ue::GameThread game_thread) {
  if (refused.actor == 0) return;
  const RefusedOpening opening = std::exchange(refused, {});
  const ue::Object actor = ue::StillAt(game_thread, opening.slot, ue::Object(opening.actor));
  gml::mod::CurrentHost().Info("chests: refused the opening of {} at tick {}",
                               actor ? ue::ObjectName(actor) : std::string("a removed chest"),
                               opening.tick);
}

void OnChestTick(ue::GameThread game_thread) {
  game_thread.Check();
  if (ChestStateHook::Target() == 0) return;
  LogRefused(game_thread);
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
  ChestInputHook::Forget();
}

Result<ChestFunctions> ResolvedChestFunctions(ue::GameThread game_thread) {
  game_thread.Check();
  if (const auto ready = Types().group.Ready(); !ready) return std::unexpected(ready.error());
  const auto spawn = Types().item_chest.spawn_contents.Implementation();
  if (!spawn) return std::unexpected(spawn.error());
  return ChestFunctions{.set_state = ChestStateHook::Target(),
                        .spawn_contents = *spawn,
                        .award = AwardGuardTarget(),
                        .input = ChestInputHook::Target()};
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

Result<void> CallChestInputIdle(ue::GameThread game_thread, int calls) {
  game_thread.Check();
  const auto& types = Types();
  if (const auto ready = types.group.Ready(); !ready) return ready;
  if (ChestInputHook::Target() == 0) return Fail("the item chest's input isn't hooked");
  const ue::Object chest = types.item_chest.DefaultObject();
  if (!chest || types.chest.state.Read(chest) != ChestState::kWait) {
    return Fail("the item chest default object is missing or its state is not Wait");
  }

  // The rule names the object as it is, in its own level; kept for the process, as the rule's
  // texts must be.
  static auto& texts = *new std::array<std::string, 2>;
  if (texts[0].empty()) {
    texts = {ue::ObjectName(ue::Outer(ue::Outer(chest))), ue::ObjectName(chest)};
  }

  // What the hook keeps between calls, put back afterwards: the game's own openings go on as if
  // the benchmark hadn't run.
  const auto kept_rules = rules;
  const auto kept_accepted = accepted;
  const RefusedOpening kept_refused = refused;
  KeepFoundNames();
  // Time a match at the last slot after five actor misses in the same level.
  rules.fill(GroundRule{
      .level = texts[0], .actor = "OtherChest", .award = GroundAward::kReplace, .reason = {}});
  rules.back() = GroundRule{
      .level = texts[0], .actor = texts[1], .award = GroundAward::kReplace, .reason = {}};
  int accepts = 0;
  for (int i = 0; i < calls; ++i) {
    accepted = {};
    {
      const timing::Scope scope(accepted_cold_time);
      FieldTriggerInputType type = FieldTriggerInputType::kReleaseDecide;
      ue::Object character = chest;
      bool bound = false;
      RecordChestInput(chest, type, character, bound);
    }
    if (accepted.back().actor == chest.Address()) ++accepts;
    RestoreFoundNames();
  }

  rules = kept_rules;
  accepted = kept_accepted;
  refused = kept_refused;
  if (accepts != calls) {
    return Fail(std::format("{} of {} benchmark releases were accepted", accepts, calls));
  }
  return {};
}

}  // namespace cvap::cv
