// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/pickups.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <format>
#include <memory>
#include <optional>
#include <span>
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
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/hook.h"
#include "ue/ue.h"

namespace cvap::cv {
namespace {

struct PickupTypes {
  ue::Declarations group{"pickups"};

  // The placed items and vestiges inherit these fields and the input override
  // (research/pickups.md).
  struct FieldTriggerItemBase : ue::Bind {
    explicit FieldTriggerItemBase(ue::Declarations& g) : Bind(g, "FieldTriggerItemBase") {}
    ue::Field<ArmamentDegenerationBuildType> degeneration_type{*this, "DegenerationType"};
    ue::Field<ue::FString> hold_state_flag_name{*this, "HoldStateFlagName"};
    ue::Field<bool> is_hold_state_exec{*this, "bIsHoldStateExec"};
    ue::Field<ue::Object> item_article{*this, "ItemArticle"};
    ue::Field<int32_t> item_count{*this, "ItemCount"};
    ue::Field<bool> get_item{*this, "bGetItem"};
    ue::MemberFunction<FieldTriggerBindingState(FieldTriggerInputType input_type,
                                                ue::Object inputter, bool bound_trigger)>
        process_input_button_event{
            *this, "ProcessInputButtonEvent", {"InputType", "Inputter", "bBoundTrigger"}};
  } item{group};

  struct FieldTriggerBase : ue::Bind {
    explicit FieldTriggerBase(ue::Declarations& g) : Bind(g, "FieldTriggerBase") {}
    ue::Field<ue::Object> hold_state{*this, "HoldState"};
  } trigger{group};

  struct HoldStateComponent : ue::Bind {
    explicit HoldStateComponent(ue::Declarations& g) : Bind(g, "HoldStateComponent") {}
    ue::MemberFunction<void(ue::FString name, bool flag, bool persistent)> set_bool_data{
        *this, "SetBooldata", {"Name", "bFlag", "bIsPersistent"}};
    ue::MemberFunction<bool(ue::FString name)> get_bool_data{*this, "GetBooldata", {"Name"}};
    ue::MemberFunction<ue::Object()> get_owner{*this, "GetOwner", {}};
  } hold{group};
};

PickupTypes& Types() {
  static auto& types = *new PickupTypes;
  return types;
}

// The input callback precedes the gain in the same engine tick. Match only on the same thread,
// with the inputting character's component and the same article and count.
struct Input {
  uint64_t tick = 0;
  PickupTarget target;
  ue::Object character;
  ue::Object article;
  int32_t count = 0;
};
thread_local Input input;
std::atomic<bool> enabled{false};

// Everything from here to ClearRules is used on the game thread only: the input and gain hooks
// check the thread before they touch it, and the tick and the refusal job run there.

// The AP layer's rules for this tick (SetGroundRules).
struct Rules {
  std::array<GroundRule, kMaxGroundRules> entries;
  std::size_t size = 0;
};
Rules rules;

// A rule's text (actor or level, static storage, so known by its address) and the engine's name
// it was found to be since the last load. The pool never removes or changes a name, so once a
// text is found, a name that isn't this one isn't the text either: later releases compare two
// integers.
struct FoundName {
  std::string_view text;
  ue::FName name;
};
// Keep the preview's ten slots on the input path. The chest shares them. When full, Is
// still compares uncached names in place (research/pickups.md, "Ground rule capacity").
std::array<FoundName, 10> found_names;

// CallPickupReleaseIdle's observer times, judged as a hook's (docs/standards/performance.md): a
// release no rule matches, and one the last rule refuses, its names compared in place as on the
// first release after a load, then found before as on every later one.
timing::Timing release_time{std::chrono::microseconds(10)};
timing::Timing refusal_cold_time{std::chrono::microseconds(10)};
timing::Timing refusal_warm_time{std::chrono::microseconds(10)};

// A release of a kReplace placement while the game runs it: the gain it makes for the
// placement's own article and count, to the inputting character, is the one withheld.
struct Release {
  memory::Address actor = 0;
  ue::Object character;
  ue::Object article;
  int32_t count = 0;
  bool withheld = false;
};
Release release;

// The last refused pickup's reason, shown once by a queued job.
struct RefusalNotice {
  std::u16string_view reason;
  bool queued = false;
};
RefusalNotice refusal;

// What the hooks changed since the last tick, for the host's log: an actor's name is read there.
struct Changed {
  int slot = 0;
  memory::Address actor = 0;
  uint64_t tick = 0;
};
Changed withheld;
Changed refused;

// One game text per reason, made once per load of the DLL (ue::FText keeps its reference).
struct Notice {
  std::u16string_view reason;
  ue::FText text;
};
// Four shared refusal reasons, independent of placement count (ap/check_recovery.cc).
std::array<std::optional<Notice>, 4> notices;

void ClearRules() {
  rules.size = 0;
  found_names = {};
  release = {};
  refusal = {};
  withheld = {};
  refused = {};
}

struct HoldWrite {
  uint64_t tick = 0;
  bool persistent = false;
  memory::Address component = 0;
  int slot = 0;
  memory::Address key = 0;
};

// The component setter can run in bursts. The hook copies a record and the next tick
// queues the recorded writes as steps, with no queue allocation inside the hook.
struct RecordedHolds {
  std::array<HoldWrite, 256> entries;
  std::size_t size = 0;
  int dropped = 0;
  int queued = 0;
};
RecordedHolds recorded;

struct Pending {
  int slot = 0;
  uint64_t tick = 0;
  uint64_t deadline = 0;
  memory::Address component = 0;
  int component_slot = 0;
  memory::Address key = 0;
  LocationTaken location;
  bool evidence_emitted = false;
};

// At 60 Hz the measured hold write followed the gain by 34 ticks (research/pickups.md).
// Allow the animation to finish, and deliver gains even if play interrupts it.
constexpr uint64_t kHoldWaitTicks = 300;

// Accessed only from game-thread jobs and the every-tick function.
struct TickFlags {
  std::size_t pickups = 0;
  std::vector<FlagSet> changes;
};

struct Candidate {
  memory::Address address = 0;
  Pending pickup;
};

struct Pickups {
  std::unordered_map<memory::Address, Pending> pending;
  std::unordered_map<memory::Address, memory::Address> actor_by_component;
  std::deque<memory::Address> order;
  std::unordered_map<memory::Address, int> completed;
  std::unordered_map<uint64_t, TickFlags> flags;
  std::optional<Candidate> candidate;
  uint64_t load_tick = 0;
  bool in_save = false;
  bool finishing = false;
  bool retiring = false;
  std::unique_ptr<Pickups> retired;
};

std::unique_ptr<Pickups>& CurrentPickups() {
  static auto& current = *new std::unique_ptr<Pickups>;
  return current;
}

Pickups& Observations() { return *CurrentPickups(); }

// Keep unclaimed flag events briefly in case they are delivered before a gain or hold job.
constexpr uint64_t kFlagHistoryTicks = kHoldWaitTicks + 2;

template <typename Map>
void EraseFirst(Map& map) {
  if (!map.empty()) map.erase(map.begin());
}

ue::Step Retire(ue::GameThread /*game_thread*/) {
  Pickups& current = Observations();
  Pickups& old = *current.retired;
  EraseFirst(old.pending);
  EraseFirst(old.actor_by_component);
  EraseFirst(old.completed);
  EraseFirst(old.flags);
  if (!old.order.empty()) old.order.pop_front();
  if (!old.pending.empty() || !old.completed.empty() || !old.flags.empty() ||
      !old.actor_by_component.empty() || !old.order.empty()) {
    return ue::Step::kMore;
  }

  auto older = std::move(old.retired);
  current.retired = std::move(older);
  current.retiring = current.retired != nullptr;
  return current.retiring ? ue::Step::kMore : ue::Step::kDone;
}

void ResetPickups(uint64_t tick, bool in_save) {
  ClearRules();
  // Flow events run before the queue. Switch to empty state in constant time and retire
  // the previous saves in budgeted steps.
  auto next = std::make_unique<Pickups>();
  next->load_tick = tick;
  next->in_save = in_save;
  next->retiring = Observations().retiring;
  next->retired = std::move(CurrentPickups());
  CurrentPickups() = std::move(next);

  Pickups& current = Observations();
  if (!current.retiring) {
    current.retiring = ue::QueueOnGameThread("pickups: retire save", &Retire).has_value();
  }
}

void ObserveFlags(ue::GameThread /*game_thread*/, const Event& event) {
  const bool loaded = std::holds_alternative<SaveLoaded>(event.data);
  if (loaded || std::holds_alternative<SaveUnloaded>(event.data) ||
      std::holds_alternative<NewGame>(event.data)) {
    ResetPickups(event.tick, loaded);
    return;
  }
  const auto* flag = std::get_if<FlagSet>(&event.data);
  Pickups& observations = Observations();
  if (flag == nullptr || !observations.in_save || event.tick < observations.load_tick) return;

  if (const auto found = observations.flags.find(event.tick); found != observations.flags.end()) {
    found->second.changes.push_back(*flag);
  } else if (ue::TickCount() - event.tick < kFlagHistoryTicks) {
    observations.flags[event.tick].changes.push_back(*flag);
  }
}

void ReleaseFlags(uint64_t tick) {
  auto& flags = Observations().flags;
  const auto found = flags.find(tick);
  if (found == flags.end() || found->second.pickups == 0) return;  // a save replaced the state
  if (--found->second.pickups == 0 && ue::TickCount() - tick >= kFlagHistoryTicks) {
    flags.erase(found);
  }
}

LocationTaken DescribeActor(ue::GameThread game_thread, ue::Object actor) {
  const auto& types = Types();
  const ue::Object world = ue::Outer(ue::Outer(actor));  // actor -> level -> world -> package
  const ue::Object article = types.item.item_article.Read(actor);
  return {.actor = ue::ObjectName(actor),
          .level = ue::ObjectName(world),
          .package = ue::ObjectName(ue::Outer(world)),
          .article = article ? ue::ObjectName(article) : std::string{},
          .count = types.item.item_count.Read(actor),
          .article_flag = ArticleFlag(game_thread, article),
          .hold_name = types.item.hold_state_flag_name.Read(actor).Text(),
          .hold_tick = {},
          .hold_value = {},
          .flags = {}};
}

Pending Snapshot(ue::GameThread game_thread, ue::Object actor, uint64_t tick, PickupTarget target) {
  const ue::Object component = Types().trigger.hold_state.Read(actor);
  return {.slot = target.slot,
          .tick = tick,
          .deadline = target.hold_expected ? tick + kHoldWaitTicks : 0,
          .component = component.Address(),
          .component_slot = component ? ue::ObjectIndex(component) : 0,
          .key = Types().item.hold_state_flag_name.Read(actor).Address(),
          .location = DescribeActor(game_thread, actor)};
}

Pending* AddPickup(memory::Address address, Pending pickup) {
  Pickups& observations = Observations();
  const memory::Address component = pickup.component;
  auto entry = observations.pending.emplace(address, std::move(pickup)).first;
  if (component != 0) observations.actor_by_component.insert_or_assign(component, address);
  observations.order.push_back(address);
  return &entry->second;
}

// The census and the live spawn use this class for chest contents (research/chests.md).
// Read its name on the live instance, since the Blueprint is absent at the first tick.
bool IsChestContents(ue::Object actor) {
  // std-exception: game-types -- the late-loaded Blueprint is identified by name, never bound.
  return ue::ClassName(actor) == "BP_FieldTriggerItemWithin_C";
}

Pending* Collect(ue::GameThread game_thread, uint64_t tick, PickupTarget target) {
  Pickups& observations = Observations();
  if (!observations.in_save || tick < observations.load_tick) return nullptr;

  const auto address = target.address;
  const auto slot = target.slot;
  if (const auto found = observations.pending.find(address); found != observations.pending.end()) {
    return found->second.slot == slot ? &found->second : nullptr;
  }
  if (const auto found = observations.completed.find(address);
      found != observations.completed.end() && found->second == slot) {
    return nullptr;
  }

  const ue::Object actor = ue::StillAt(game_thread, slot, ue::Object(address));
  if (!actor || !Types().item.get_item.Read(actor) || IsChestContents(actor)) return nullptr;
  return AddPickup(address, Snapshot(game_thread, actor, tick, target));
}

void EmitPickupEvidence(ue::GameThread game_thread, Pending& pending) {
  if (std::exchange(pending.evidence_emitted, true)) return;
  const auto& location = pending.location;
  Emit(game_thread, {.tick = pending.tick,
                     .data = PickupEvidence{.actor = location.actor,
                                            .level = location.level,
                                            .gained = location.gained,
                                            .held = location.hold_value.value_or(false),
                                            .persistent = location.hold_persistent}});
}

ue::Step Finish(ue::GameThread game_thread) {
  Pickups& observations = Observations();
  observations.finishing = false;
  if (!observations.in_save || observations.order.empty() || ProgressWritesPending(game_thread) ||
      ItemGainsPending(game_thread)) {
    return ue::Step::kDone;
  }

  const memory::Address address = observations.order.front();
  Pending& pending = observations.pending.at(address);
  if (!pending.location.hold_tick && (recorded.queued != 0 || ue::TickCount() < pending.deadline)) {
    return ue::Step::kDone;
  }

  const uint64_t tick = pending.tick;
  if (const auto flags = observations.flags.find(tick); flags != observations.flags.end()) {
    pending.location.flags = flags->second.changes;
  }
  observations.completed.insert_or_assign(address, pending.slot);
  LocationTaken location = std::move(pending.location);
  if (const auto found = observations.actor_by_component.find(pending.component);
      found != observations.actor_by_component.end() && found->second == address) {
    observations.actor_by_component.erase(found);
  }
  observations.order.pop_front();
  observations.pending.erase(address);
  ReleaseFlags(tick);
  Emit(game_thread, {.tick = tick, .data = std::move(location)});
  return ue::Step::kDone;
}

// Whether `name` is `text`: by the name found for it before, else compared in place and kept
// once found. Nothing if the name can't be read.
std::optional<bool> Is(ue::FName name, std::string_view text) {
  const auto same_text = [&](const FoundName& found) {
    return found.text.data() == text.data() && found.text.size() == text.size();
  };
  if (const auto known = std::ranges::find_if(found_names, same_text); known != found_names.end()) {
    return known->name == name;
  }
  const std::optional<bool> is = ue::NameIs(name, text);
  if (is == true) {
    const auto free = std::ranges::find_if(
        found_names, [](const FoundName& found) { return found.text.data() == nullptr; });
    if (free != found_names.end()) *free = {.text = text, .name = name};
  }
  return is;
}

// A pickup whose names can't be read while some placement is randomized: it might be one, so it
// is refused, with no notice (no reason names it).
constexpr GroundRule kUnreadable{
    .level = {}, .actor = {}, .award = GroundAward::kRefuse, .reason = {}};

// The rule for `actor`, compared by name only on a release while some rule isn't vanilla.
const GroundRule* RuleFor(ue::Object actor) {
  const auto listed = std::span(rules.entries).first(rules.size);
  if (std::ranges::all_of(
          listed, [](const GroundRule& rule) { return rule.award == GroundAward::kVanilla; })) {
    return nullptr;
  }
  const ue::FName name = ue::NameOf(actor);
  const ue::FName level = ue::NameOf(ue::Outer(ue::Outer(actor)));  // level -> world
  bool unreadable = false;
  for (const GroundRule& rule : listed) {
    const std::optional<bool> in_level = Is(level, rule.level);
    const std::optional<bool> is_actor = in_level == true ? Is(name, rule.actor) : in_level;
    if (is_actor == true) return &rule;
    unreadable = unreadable || !is_actor.has_value();
  }
  return unreadable ? &kUnreadable : nullptr;
}

// Before the original: a refused placement's release becomes the game's cancel, as does a replaced
// one's Force, and a replaced one's release arms the withheld gain for the duration of this call.
void RecordInput(ue::Object actor, FieldTriggerInputType& input_type, ue::Object& character,
                 bool& /*bound_trigger*/) {
  if (!enabled || !character || !ue::IsGameThread() ||
      (input_type != FieldTriggerInputType::kReleaseDecide &&
       input_type != FieldTriggerInputType::kForce)) {
    return;
  }
  const GroundRule* rule = RuleFor(actor);
  const GroundAward award = rule == nullptr ? GroundAward::kVanilla : rule->award;
  if (award == GroundAward::kRefuse) {
    input_type = FieldTriggerInputType::kReleaseCancel;
    NoteRefusal(rule->reason);
    refused = {.slot = ue::ObjectIndex(actor), .actor = actor.Address(), .tick = ue::TickCount()};
    return;
  }
  // Where Force gives hasn't been observed (research/pickups.md, "Gaps after the Steam run"), so
  // its gain can't be known to be the one withheld: a replaced placement's Force is the cancel.
  if (award == GroundAward::kReplace && input_type == FieldTriggerInputType::kForce) {
    input_type = FieldTriggerInputType::kReleaseCancel;
    return;
  }

  const auto& item = Types().item;
  if (ChestAwardArmed()) {
    NoteChestContentsInput(actor, character, IsChestContents(actor), item.item_article.Read(actor),
                           item.item_count.Read(actor));
  }
  input = {.tick = ue::TickCount(),
           .target = {.slot = ue::ObjectIndex(actor),
                      .address = actor.Address(),
                      .hold_expected = item.is_hold_state_exec.Read(actor)},
           .character = character,
           .article = item.item_article.Read(actor),
           .count = item.item_count.Read(actor)};
  // Without a hold write nothing would prove the pickup, so the award stays the game's.
  if (award == GroundAward::kReplace && input.target.hold_expected) {
    release = {.actor = actor.Address(),
               .character = character,
               .article = input.article,
               .count = input.count};
  }
}

// After the original: the release's withheld gain ends with it.
void EndInput(ue::Object actor, FieldTriggerInputType /*input_type*/, ue::Object /*character*/,
              bool /*bound_trigger*/) {
  if (!ue::IsGameThread()) return;  // the release state is the game thread's
  if (release.actor != 0 && release.actor == actor.Address()) release = {};
}

}  // namespace

static void RecordHold(ue::Object component, ue::FString name, bool value, bool persistent) {
  if (!value || !component || !enabled || !ue::IsGameThread()) return;
  if (recorded.size == recorded.entries.size()) {
    ++recorded.dropped;
    return;
  }

  HoldWrite& write = recorded.entries.at(recorded.size++);
  write.tick = ue::TickCount();
  write.persistent = persistent;
  write.component = component.Address();
  write.slot = ue::ObjectIndex(component);
  // The native pickup passes its field by reference (research/pickups.md). The queued
  // job compares addresses and reads the actor's field. It never dereferences this argument.
  write.key = name.Address();
}

static Pending* PickupForHold(ue::GameThread game_thread, const HoldWrite& write) {
  Pickups& observations = Observations();
  if (!observations.in_save || write.tick < observations.load_tick) return nullptr;
  const auto found = observations.actor_by_component.find(write.component);
  if (found != observations.actor_by_component.end()) {
    // Finish can destroy the trigger before this job. The earlier gain copied its identity.
    Pending& pending = observations.pending.at(found->second);
    if (pending.component_slot == write.slot) {
      return write.key == pending.key ? &pending : nullptr;
    }
  }

  if (auto& candidate = observations.candidate;
      candidate && candidate->pickup.component == write.component &&
      candidate->pickup.component_slot == write.slot && candidate->pickup.key == write.key) {
    const memory::Address address = candidate->address;
    if (const auto completed = observations.completed.find(address);
        completed != observations.completed.end() && completed->second == candidate->pickup.slot) {
      return nullptr;
    }
    Pending pickup = std::move(candidate->pickup);
    candidate.reset();
    pickup.tick = write.tick;
    return AddPickup(address, std::move(pickup));
  }

  const auto component = ue::StillAt(game_thread, write.slot, ue::Object(write.component));
  if (!component) return nullptr;
  const auto actor = ue::Outer(component);
  const auto& types = Types();
  if (!actor || !types.item.Is(actor) || types.trigger.hold_state.Read(actor) != component ||
      types.item.hold_state_flag_name.Read(actor).Address() != write.key) {
    return nullptr;
  }
  return Collect(game_thread, write.tick,
                 {.slot = ue::ObjectIndex(actor), .address = actor.Address()});
}

static void CollectHold(ue::GameThread game_thread, const HoldWrite& write) {
  Pending* pending = PickupForHold(game_thread, write);
  if (pending == nullptr || pending->location.gained || pending->location.hold_tick) {
    ReleaseFlags(write.tick);
  }
  if (pending == nullptr || pending->location.hold_tick) return;

  pending->location.hold_tick = write.tick;
  pending->location.hold_value = true;
  pending->location.hold_persistent = write.persistent;
  EmitPickupEvidence(game_thread, *pending);
}

static void QueueHolds() {
  if (recorded.dropped != 0) {
    gml::mod::CurrentHost().Error("pickups: dropped {} hold writes from one tick",
                                  std::exchange(recorded.dropped, 0));
  }
  if (recorded.size == 0) return;

  const auto entries = std::span(recorded.entries).first(recorded.size);
  std::vector<HoldWrite> batch(entries.begin(), entries.end());
  recorded.size = 0;
  for (const HoldWrite& write : batch) KeepPickupFlags(write.tick);
  if (ue::QueueOnGameThread(
          "pickups: hold writes",
          [batch = std::move(batch), next = std::size_t{0}](ue::GameThread game_thread) mutable {
            EvidenceStep step(recorded.queued);
            const HoldWrite& write = batch.at(next++);
            CollectHold(game_thread, write);
            return step.Continue(next != batch.size());
          })) {
    ++recorded.queued;
  }  // else the queue is closing
}

using InputHook =
    ue::RewritingNativeHook<decltype(PickupTypes::FieldTriggerItemBase::process_input_button_event),
                            &RecordInput, &EndInput>;
using HoldHook =
    ue::NativeHook<decltype(PickupTypes::HoldStateComponent::set_bool_data), &RecordHold>;

ue::Declarations& PickupDeclarations() { return Types().group; }

Result<void> InstallPickupHooks(const gml::mod::Host& host) {
  const auto input_hook = InputHook::Install(host, Types().item.process_input_button_event);
  if (!input_hook) return std::unexpected(input_hook.error());
  const auto hold_hook = HoldHook::Install(host, Types().hold.set_bool_data);
  if (!hold_hook) return std::unexpected(hold_hook.error());
  CurrentPickups() = std::make_unique<Pickups>();
  Subscribe(&ObserveFlags);
  timing::Register(
      "hook FieldTriggerItemBase:ProcessInputButtonEvent, releases against randomized rules",
      &release_time);
  timing::Register(
      "hook FieldTriggerItemBase:ProcessInputButtonEvent, refusals, names compared in place",
      &refusal_cold_time);
  timing::Register(
      "hook FieldTriggerItemBase:ProcessInputButtonEvent, refusals, names found before",
      &refusal_warm_time);
  enabled = true;
  host.Info("pickups: hooked input at {:016X}, hold-state bool writes at {:016X}", *input_hook,
            *hold_hook);
  return {};
}

void ForgetPickupHooks() {
  enabled = false;
  Unsubscribe(&ObserveFlags);
  CurrentPickups().reset();  // StopGameThread closed the queue and waited for its running step.
  InputHook::Forget();
  HoldHook::Forget();
}

void SetGroundRules(ue::GameThread game_thread, std::span<const GroundRule> rules_now) {
  game_thread.Check();
  const auto kept = rules_now.first(std::min(rules_now.size(), rules.entries.size()));
  std::ranges::copy(kept, rules.entries.begin());
  rules.size = kept.size();
}

bool WithholdPickupGain(ue::Object component, ue::Object article, int32_t count) {
  if (!enabled || release.actor == 0 || release.withheld || !article ||
      article != release.article || count != release.count ||
      ue::Outer(component) != release.character) {
    return false;
  }
  release.withheld = true;
  withheld = {.slot = ue::ObjectIndex(ue::Object(release.actor)),
              .actor = release.actor,
              .tick = ue::TickCount()};
  return true;
}

PickupTarget MatchPickupGain(ue::Object component, ue::Object article, int32_t count,
                             uint64_t tick) {
  if (!enabled || input.tick != tick || input.target.address == 0 || article != input.article ||
      count != input.count || ue::Outer(component) != input.character) {
    return {};
  }
  return std::exchange(input.target, PickupTarget{});
}

void KeepPickupFlags(uint64_t tick) {
  Pickups& observations = Observations();
  if (observations.in_save && tick >= observations.load_tick) ++observations.flags[tick].pickups;
}

void CollectPickupGain(ue::GameThread game_thread, uint64_t tick, PickupTarget target) {
  if (target.address == 0) return;
  Pending* pending = Collect(game_thread, tick, target);
  if (pending == nullptr || pending->location.gained) {
    ReleaseFlags(tick);
    return;
  }
  if (pending->location.hold_tick) ReleaseFlags(pending->tick);
  pending->tick = tick;
  pending->location.gained = true;
  EmitPickupEvidence(game_thread, *pending);
}

std::optional<bool> ReadTriggerHold(ue::GameThread game_thread, ue::Object actor,
                                    std::u16string_view name) {
  const auto& types = Types();
  if (!types.group.Ready()) return std::nullopt;
  const ue::Object component = types.trigger.hold_state.Read(actor);
  if (!component) return std::nullopt;
  return types.hold.get_bool_data.Call(game_thread, component, name);
}

std::optional<TriggerUse> GroundItemUse(ue::GameThread game_thread, ue::Object actor) {
  const auto& types = Types();
  if (!types.group.Ready() || !types.item.Is(actor) || IsChestContents(actor)) return std::nullopt;
  const std::u16string name = types.item.hold_state_flag_name.Read(actor).Wide();
  const std::optional<bool> held = ReadTriggerHold(game_thread, actor, name);
  if (!held) return std::nullopt;
  const Pickups& observations = Observations();
  const memory::Address address = actor.Address();
  const int slot = ue::ObjectIndex(actor);
  const auto completed = observations.completed.find(address);
  if (*held || types.item.get_item.Read(actor) ||
      (completed != observations.completed.end() && completed->second == slot)) {
    return TriggerUse::kDone;
  }
  // A release this module saw, until its pickup completes or the hold wait ends.
  const bool released = release.actor == address || observations.pending.contains(address) ||
                        (input.target.address == address && input.target.slot == slot &&
                         ue::TickCount() - input.tick < kHoldWaitTicks);
  return released ? TriggerUse::kBusy : TriggerUse::kIdle;
}

#ifdef CVAP_DEV
std::optional<PlacementState> PickupPlacement(ue::GameThread game_thread, ue::Object actor) {
  const auto& types = Types();
  if (!types.group.Ready() || !types.item.Is(actor)) return std::nullopt;
  const std::u16string name = types.item.hold_state_flag_name.Read(actor).Wide();
  return GroundPlacementState(ReadTriggerHold(game_thread, actor, name),
                              types.item.get_item.Read(actor));
}
#endif

PickupHooks SeenPickupHooks() { return {.input = InputHook::Target(), .hold = HoldHook::Target()}; }

Result<void> CallPickupInputIdle(ue::GameThread game_thread, int calls) {
  const auto& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) return ready;
  const auto before = InputHook::ObserverTime().Peek().count;
  for (int i = 0; i < calls; ++i) {
    if (types.item.process_input_button_event.Call(game_thread, types.item.DefaultObject(),
                                                   FieldTriggerInputType::kPressCancel, {},
                                                   false) != FieldTriggerBindingState::kUpdate) {
      return Fail("pickup cancel did not return Update");
    }
  }
  const auto after = InputHook::ObserverTime().Peek().count;
  if (after < before || std::cmp_less(after - before, calls)) {
    return Fail("the pickup input observer did not see every idle call");
  }
  return {};
}

// One release of `item` through the input hook's observers, timed, with the detour's own
// conversions and write-back but without the game's original: a real release would pick the item
// up. The input type the observers left.
static FieldTriggerInputType ReleaseIdle(ue::Object item, timing::Timing& time) {
  const timing::Scope scope(time);
  void* self = memory::Pointer(item.Address());
  FieldTriggerInputType type = FieldTriggerInputType::kReleaseDecide;
  void* character = self;
  bool bound = false;
  if (!InputHook::Observers::Rewrite(self, type, character, bound)) return type;
  InputHook::Observers::Done(self, type, character, bound);
  return type;
}

Result<void> CallPickupReleaseIdle(ue::GameThread game_thread, int calls) {
  game_thread.Check();
  const auto& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) return ready;
  const ue::Object item = types.item.DefaultObject();
  if (!item) return Fail("the field item class has no default object");

  // A randomized room's three placements, in the item's own level and named as it is but for one
  // more character, so each actor is read to its end and isn't it; then the last one named as it
  // is, and refused, with no reason to show. Kept for the process and written once, as the rules'
  // texts must be.
  static auto& texts = *new std::array<std::string, 5>;
  if (texts[0].empty()) {
    const std::string name = ue::ObjectName(item);
    texts = {ue::ObjectName(ue::Outer(ue::Outer(item))), name + "0", name + "1", name + "2", name};
  }
  const auto rule = [](std::string_view actor, GroundAward award) {
    return GroundRule{.level = texts[0], .actor = actor, .award = award, .reason = {}};
  };

  // What the hook keeps between calls, put back afterwards: the game's own releases go on as if
  // the benchmark hadn't run.
  const Rules kept_rules = rules;
  const auto kept_names = found_names;
  const Input kept_input = input;
  const Release kept_release = release;
  const RefusalNotice kept_refusal = refusal;
  const Changed kept_refused = refused;
  rules.entries = {rule(texts[1], GroundAward::kReplace),
                   rule(texts[2], GroundAward::kReplace),
                   rule(texts[3], GroundAward::kReplace),
                   {}};
  rules.size = 3;
  found_names = {};
  release = {};
  refused = {};
  bool matched = false;
  for (int i = 0; i < calls; ++i) {
    matched = ReleaseIdle(item, release_time) != FieldTriggerInputType::kReleaseDecide || matched;
  }
  matched = matched || release.actor != 0 || refused.actor != 0;

  rules.entries[2] = rule(texts[4], GroundAward::kRefuse);
  int refusals = 0;
  for (int i = 0; i < calls; ++i) {
    found_names = {};
    if (ReleaseIdle(item, refusal_cold_time) == FieldTriggerInputType::kReleaseCancel) ++refusals;
  }
  for (int i = 0; i < calls; ++i) {
    if (ReleaseIdle(item, refusal_warm_time) == FieldTriggerInputType::kReleaseCancel) ++refusals;
  }
  const bool refused_item = refused.actor == item.Address();

  rules = kept_rules;
  found_names = kept_names;
  input = kept_input;
  release = kept_release;
  refusal = kept_refusal;
  refused = kept_refused;
  if (matched) return Fail("a benchmark release matched a placement it isn't");
  if (refusals != 2 * calls || !refused_item) {
    return Fail(std::format("{} of {} benchmark releases were refused", refusals, 2 * calls));
  }
  return {};
}

Result<void> CallPickupHoldIdle(ue::GameThread game_thread, int calls) {
  const auto& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) return ready;

  const ue::Object component = types.hold.DefaultObject();
  if (!component || types.hold.get_owner.Call(game_thread, component)) {
    return Fail("the hold-state component default object is missing or has an owner");
  }
  const auto before = HoldHook::ObserverTime().Peek().count;
  for (int i = 0; i < calls; ++i) {
    types.hold.set_bool_data.Call(game_thread, component, std::u16string_view{}, false, false);
  }
  const auto after = HoldHook::ObserverTime().Peek().count;
  if (after < before || std::cmp_less(after - before, calls)) {
    return Fail("the hold-state observer did not see every idle call");
  }
  return {};
}

static void RememberUnmatchedInput(ue::GameThread game_thread, const Input& recent) {
  if (recent.target.address == 0 || !recent.target.hold_expected) return;
  Pickups& observations = Observations();
  if (recent.tick < observations.load_tick) return;

  // A placement can finish without a matching item RPC. Remember the elected trigger while
  // it is still live so a later persistent hold write can identify it after Finish destroys it.
  const auto actor =
      ue::StillAt(game_thread, recent.target.slot, ue::Object(recent.target.address));
  if (actor && !IsChestContents(actor)) {
    observations.candidate =
        Candidate{.address = recent.target.address,
                  .pickup = Snapshot(game_thread, actor, recent.tick, recent.target)};
  }
}

static Result<ue::FText> NoticeText(ue::GameThread game_thread, std::u16string_view reason) {
  for (auto& notice : notices) {
    if (notice && notice->reason == reason) return notice->text;
  }
  const auto free = std::ranges::find_if(notices, [](const auto& notice) { return !notice; });
  if (free == notices.end()) return Fail("pickups: too many refusal reasons");
  const auto text = StringToText(game_thread, reason);
  if (!text) return std::unexpected(text.error());
  *free = Notice{.reason = reason, .text = *text};
  return *text;
}

std::optional<bool> IsPlacementName(ue::FName name, std::string_view text) {
  return Is(name, text);
}

static decltype(found_names) kept_found_names;

void KeepFoundNames() { kept_found_names = found_names; }

void RestoreFoundNames() { found_names = kept_found_names; }

void NoteRefusal(std::u16string_view reason) {
  refusal = {.reason = reason, .queued = refusal.queued};
}

// Shows the refusal once, while the prompt is still up: the popup gives no answer to retry on
// (research/native-ui.md, "Popup message").
static ue::Step ShowRefusalNotice(ue::GameThread game_thread) {
  const std::u16string_view reason = std::exchange(refusal, {}).reason;
  if (reason.empty()) return ue::Step::kDone;
  const auto text = NoticeText(game_thread, reason);
  const Result<void> shown =
      text ? ShowFieldPopup(game_thread, *text) : Result<void>(std::unexpected(text.error()));
  if (!shown) {
    gml::mod::CurrentHost().Error("pickups: the refusal notice failed: {}", shown.error().message);
  }
  return ue::Step::kDone;
}

static void LogChanged(ue::GameThread game_thread, Changed& changed, const char* what) {
  if (changed.actor == 0) return;
  const ue::Object actor = ue::StillAt(game_thread, changed.slot, ue::Object(changed.actor));
  gml::mod::CurrentHost().Info("pickups: {} {} at tick {}", what,
                               actor ? ue::ObjectName(actor) : std::string("a removed trigger"),
                               changed.tick);
  changed = {};
}

void OnPickupTick(ue::GameThread game_thread) {
  if (!enabled) return;
  LogChanged(game_thread, withheld, "withheld the game's award of");
  LogChanged(game_thread, refused, "refused the pickup of");
  if (!refusal.reason.empty() && !refusal.queued) {
    refusal.queued =
        ue::QueueOnGameThread("pickups: refusal notice", &ShowRefusalNotice).has_value();
  }
  const Input recent = std::exchange(input, Input{});
  Pickups& observations = Observations();
  if (!observations.in_save && !InField(game_thread)) {
    recorded.size = 0;
    return;
  }
  observations.in_save = true;
  RememberUnmatchedInput(game_thread, recent);
  QueueHolds();
  const uint64_t now = ue::TickCount();
  if (observations.candidate && now - observations.candidate->pickup.tick >= kHoldWaitTicks) {
    observations.candidate.reset();
  }
  // Keep a gain's flag changes through its finalization tick.
  if (now >= kFlagHistoryTicks) {
    const auto expired = observations.flags.find(now - kFlagHistoryTicks);
    if (expired != observations.flags.end() && expired->second.pickups == 0) {
      observations.flags.erase(expired);
    }
  }
  if (observations.order.empty() || observations.finishing) return;
  const Pending& pending = observations.pending.at(observations.order.front());
  if (!pending.location.hold_tick && now < pending.deadline) return;
  observations.finishing = ue::QueueOnGameThread("pickups: LocationTaken", &Finish).has_value();
}

}  // namespace cvap::cv
