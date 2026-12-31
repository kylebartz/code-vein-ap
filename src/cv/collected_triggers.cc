// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/collected_triggers.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"
#include "base/timing.h"
#include "cv/modules.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

// FieldTriggerBase's state enum (Dumper-7 SDK, Extensions_structs.hpp).
enum class FieldTriggerState : uint8_t { kHidden = 0, kActive = 1 };

}  // namespace cvap::cv

template <>
struct cvap::ue::GameEnum<cvap::cv::FieldTriggerState> {
  using E = cvap::cv::FieldTriggerState;
  static constexpr std::string_view kName = "EFieldTriggerState";
  static constexpr std::array<EnumValueName<E>, 2> kValues = {
      {{E::kHidden, "Hidden"}, {E::kActive, "Active"}}};
};

namespace cvap::cv {

namespace {

// The profiles SetState gives a trigger's shapes: static, and read back live on the Coin and the
// first chest (research/pickups.md, "Trigger state").
constexpr std::string_view kActiveProfile = "OverlapAllDynamic";
constexpr std::string_view kHiddenProfile = "NoCollision";

// As the arena gate's cap (cv/arena_gate.cc): each entry is checked as a live object.
constexpr int kMaxLevelActors = 8192;

// Made on first use and never destroyed (ue/declare.h).
struct TriggerTypes {
  ue::Declarations group{"collected triggers"};

  struct FieldTriggerBase : ue::Bind {
    explicit FieldTriggerBase(ue::Declarations& g) : Bind(g, "FieldTriggerBase") {}
    ue::Field<FieldTriggerState> state{*this, "State"};
    ue::MemberFunction<void(FieldTriggerState)> set_state{*this, "SetState", {"InState"}};
    ue::MemberFunction<void()> activate{*this, "ActivateAndUpdateOverlaps", {}};
  } trigger{group};

  // The one shape each owns (research/pickups.md, "Trigger state").
  struct FieldTriggerItemBase : ue::Bind {
    explicit FieldTriggerItemBase(ue::Declarations& g) : Bind(g, "FieldTriggerItemBase") {}
    ue::Field<ue::Object> binding_area{*this, "BindingArea"};
  } item{group};

  struct ChestBase : ue::Bind {
    explicit ChestBase(ue::Declarations& g) : Bind(g, "ChestBase") {}
    ue::Field<ue::Object> binding_area{*this, "BindingArea"};
  } chest{group};
};

TriggerTypes& Types() {
  static auto& types = *new TriggerTypes;
  return types;
}

// The triggers this module hid, by slot. Plain data in the host's state, so a later load of the
// DLL still shows a trigger an earlier one hid (docs/standards/hot-reload.md); checked against the
// game before any use, and cleared once shown or gone.
struct HiddenTrigger {
  int32_t slot = -1;
  memory::Address actor = 0;
};

// The records in two blocks: the first four under the name and layout of the four-slot DLL
// (62338c4 and before), filled first, and the rest in a block of their own. The host refuses a
// name asked with another size, so one grown block would lose an earlier DLL's records across the
// reload and leave its triggers hidden; this way each DLL, newer or older, finds the four it
// knows, and a later one the rest. An older DLL leaves the rest as they are.
constexpr std::size_t kFourSlotRecords = 4;
template <std::size_t Count>
struct HiddenTriggers {
  std::array<HiddenTrigger, Count> entries;
};

template <std::size_t Count>
std::span<HiddenTrigger> Block(const char* name) {
  if (auto* held = gml::mod::CurrentHost().State<HiddenTriggers<Count>>(name); held != nullptr) {
    return held->entries;
  }
  static HiddenTriggers<Count> local;  // no host state (the tests' host): this load only
  return local.entries;
}

std::array<std::span<HiddenTrigger>, 2> Held() {
  return {
      Block<kFourSlotRecords>("cvap.collected-triggers.hidden.v1"),
      Block<kMaxCollectedPlacements - kFourSlotRecords>("cvap.collected-triggers.hidden.more.v1")};
}

bool IsPlacement(ue::Object actor, const CollectedPlacement& placement) {
  return ue::NameIs(ue::NameOf(actor), placement.actor) == true &&
         ue::NameIs(ue::NameOf(ue::Outer(ue::Outer(actor))), placement.level) ==  // level -> world
             true;
}

std::optional<TriggerUse> UseOf(ue::GameThread game_thread, ue::Object actor) {
  if (const auto use = GroundItemUse(game_thread, actor)) return use;
  return ChestUse(game_thread, actor);
}

// A trigger as this module reads it: its state and its BindingArea's profile.
struct Reading {
  FieldTriggerState state{};
  ue::FName profile;

  [[nodiscard]] bool Is(FieldTriggerState expected, std::string_view expected_profile) const {
    return state == expected && ue::NameIs(profile, expected_profile) == true;
  }
  [[nodiscard]] std::string Describe() const {
    return std::format("state {}, profile {}", static_cast<int>(state), profile.Text());
  }
};

Result<Reading> ReadTrigger(ue::GameThread game_thread, ue::Object actor) {
  const TriggerTypes& types = Types();
  ue::Object area;
  if (types.item.Is(actor)) area = types.item.binding_area.Read(actor);
  if (types.chest.Is(actor)) area = types.chest.binding_area.Read(actor);
  if (!area || ue::Outer(area) != actor) {
    return Fail(std::format("{}'s BindingArea isn't its own component", ue::Path(actor)));
  }
  return Reading{.state = types.trigger.state.Read(actor),
                 .profile = CollisionProfileName(game_thread, area)};
}

// Shows a trigger this module hid, if it still reads as left and is still unused; otherwise
// leaves it as it is, which is no failure.
Result<void> Show(ue::GameThread game_thread, ue::Object actor) {
  const Result<Reading> before = ReadTrigger(game_thread, actor);
  if (!before) return std::unexpected(before.error());
  if (!before->Is(FieldTriggerState::kHidden, kHiddenProfile)) {
    gml::mod::CurrentHost().Info(
        "collected triggers: {} reads {}, changed by something else, so "
        "it is left alone",
        ue::Path(actor), before->Describe());
    return {};
  }
  if (UseOf(game_thread, actor) != TriggerUse::kIdle) {
    gml::mod::CurrentHost().Info(
        "collected triggers: {} was used while hidden, so it is left alone", ue::Path(actor));
    return {};
  }
  Types().trigger.activate.Call(game_thread, actor);
  const Result<Reading> after = ReadTrigger(game_thread, actor);
  if (!after) return std::unexpected(after.error());
  if (!after->Is(FieldTriggerState::kActive, kActiveProfile)) {
    return Fail(std::format("{} read {} after it was shown", ue::Path(actor), after->Describe()));
  }
  gml::mod::CurrentHost().Info("collected triggers: showed {}", ue::Path(actor));
  return {};
}

// Hides an unused trigger that reads as the game made it, recorded before the setter so a failed
// read back is put back at once; leaves one that reads otherwise as it is, which is no failure.
Result<void> Hide(ue::GameThread game_thread, ue::Object actor) {
  const Result<Reading> before = ReadTrigger(game_thread, actor);
  if (!before) return std::unexpected(before.error());
  if (!before->Is(FieldTriggerState::kActive, kActiveProfile)) {
    gml::mod::CurrentHost().Info(
        "collected triggers: {} reads {}, not as the game made it, so it is left alone",
        ue::Path(actor), before->Describe());
    return {};
  }
  HiddenTrigger* free = nullptr;
  for (const std::span<HiddenTrigger> block : Held()) {
    const auto empty = std::ranges::find(block, memory::Address{0}, &HiddenTrigger::actor);
    if (empty != block.end()) {
      free = &*empty;
      break;
    }
  }
  if (free == nullptr) return Fail("no record left for another hidden trigger");

  *free = {.slot = ue::ObjectIndex(actor), .actor = actor.Address()};
  const TriggerTypes& types = Types();
  types.trigger.set_state.Call(game_thread, actor, FieldTriggerState::kHidden);
  const Result<Reading> after = ReadTrigger(game_thread, actor);
  if (!after || !after->Is(FieldTriggerState::kHidden, kHiddenProfile)) {
    const std::string read = after ? after->Describe() : after.error().message;
    types.trigger.activate.Call(game_thread, actor);
    const Result<Reading> back = ReadTrigger(game_thread, actor);
    // Kept recorded unless it reads Active again: only a trigger this module set is ever shown.
    if (back && back->Is(FieldTriggerState::kActive, kActiveProfile)) *free = {};
    return Fail(std::format("{} read {} after it was hidden; shown again: {}", ue::Path(actor),
                            read, back ? back->Describe() : back.error().message));
  }
  gml::mod::CurrentHost().Info("collected triggers: hid {}", ue::Path(actor));
  return {};
}

}  // namespace

// Static, outside the anonymous namespace: the lambdas they hand to std::function would otherwise
// put the folder-dependent namespace's name in the release DLL (cmake/package.cmake).
// One walk of `level` for every placement `wanted` marks: `found[i]` is placement i's trigger, or
// stays empty if the level has none (a taken item's actor is gone: research/engine.md, "nearest").
static Result<void> FindPlacements(ue::GameThread game_thread, ue::Object level,
                                   std::span<const CollectedPlacement> collected,
                                   std::span<const bool> wanted, std::span<ue::Object> found) {
#ifdef CVAP_DEV
  const timing::Clock::time_point start = timing::Clock::now();
#endif
  const TriggerTypes& types = Types();
  const Result<ue::Object> walked =
      ue::FindLevelActor(game_thread, level, kMaxLevelActors, [&](ue::Object actor) {
        if (!types.trigger.Is(actor)) return false;
        for (std::size_t i = 0; i < collected.size(); ++i) {
          if (wanted[i] && !found[i] && IsPlacement(actor, collected[i])) found[i] = actor;
        }
        return false;  // on to the end: each placement is matched once
      });
#ifdef CVAP_DEV
  gml::mod::CurrentHost().Info("collected triggers: walked {} ({} actors) in {}", ue::Path(level),
                               ue::LevelActorCount(level).value_or(-1),
                               timing::Describe(timing::Clock::now() - start));
#endif
  if (!walked) return std::unexpected(walked.error());
  return {};
}

static Result<ue::Object> LoadedLevel(ue::GameThread game_thread, std::string_view level,
                                      bool& retry) {
  const std::string suffix = std::format("/{}", level);
  const Result<StreamedLevel> streamed = FindStreamedLevel(
      game_thread, [&](ue::FName package) { return package.Text().ends_with(suffix); });
  if (!streamed) return std::unexpected(streamed.error());
  if (streamed->listed && !streamed->level) retry = true;  // no walk: the level isn't there yet
  return streamed->level;
}

namespace {

// Whether the record's slot still holds its object, which StillAt may still refuse as busy (as
// cv/inventory_cursor.cc's owner).
bool InSlot(const HiddenTrigger& record) {
  return record.slot >= 0 && record.slot < ue::detail::ObjectCount() &&
         ue::detail::ObjectAt(record.slot) == ue::Object(record.actor);
}

// Shows each held trigger that isn't listed now, drops the records of those gone, shown or left
// alone, and marks the listed placements still hidden. Keeps a busy trigger's record, and sets
// `retry`. Goes on past a failure, whose record it keeps, and returns the first.
[[nodiscard]] Result<void> ShowUnlisted(ue::GameThread game_thread,
                                        std::span<const CollectedPlacement> collected,
                                        std::span<bool> hidden, bool& retry) {
  Result<void> result;
  for (HiddenTrigger& record : Held() | std::views::join) {
    if (record.actor == 0) continue;
    const ue::Object actor = ue::StillAt(game_thread, record.slot, ue::Object(record.actor));
    if (!actor && InSlot(record)) {
      // Busy (loading or being destroyed): never read, kept until its slot holds it readable or no
      // longer. The level walk skips it too (ue::FindLevelActor), so it isn't hidden twice.
      retry = true;
      continue;
    }
    if (!actor || !Types().trigger.Is(actor)) {
      record = {};  // gone with its level, whose next load is as the game made it
      continue;
    }
    bool listed = false;
    for (std::size_t i = 0; i < collected.size(); ++i) {
      if (IsPlacement(actor, collected[i])) listed = hidden[i] = true;
    }
    if (listed) continue;
    // Kept past a failed show, so this load or a later one tries it again.
    if (const Result<void> shown = Show(game_thread, actor); !shown) {
      if (result) result = shown;
      continue;
    }
    record = {};
  }
  return result;
}

// Hides the triggers of the `wanted` placements, all in one level. Goes on past a failure, and
// returns the first.
Result<void> HideInLevel(ue::GameThread game_thread, std::span<const CollectedPlacement> collected,
                         std::span<const bool> wanted, bool& retry) {
  const std::size_t first =
      static_cast<std::size_t>(std::ranges::find(wanted, true) - wanted.begin());
  const Result<ue::Object> level = LoadedLevel(game_thread, collected[first].level, retry);
  if (!level) return std::unexpected(level.error());
  if (!*level) return {};
  std::array<ue::Object, kMaxCollectedPlacements> found{};
  const std::span actors = std::span(found).first(collected.size());
  if (const Result<void> walk = FindPlacements(game_thread, *level, collected, wanted, actors);
      !walk) {
    return walk;
  }

  Result<void> result;
  for (const ue::Object actor : actors) {
    if (!actor) continue;
    const std::optional<TriggerUse> use = UseOf(game_thread, actor);
    if (!use) {
      if (result) {
        result =
            Fail(std::format("{} isn't a ground item or item chest with a hold", ue::Path(actor)));
      }
      continue;
    }
    if (*use == TriggerUse::kBusy) retry = true;
    if (*use != TriggerUse::kIdle) continue;
    if (const Result<void> hid = Hide(game_thread, actor); !hid && result) result = hid;
  }
  return result;
}

}  // namespace

Result<CollectedTriggers> SetCollectedTriggers(ue::GameThread game_thread,
                                               std::span<const CollectedPlacement> collected) {
  game_thread.Check();
  for (const ue::Declarations* group :
       {&Types().group, &ArenaGateDeclarations(), &PickupDeclarations()}) {
    if (const Result<void> ready = group->Ready(); !ready) return std::unexpected(ready.error());
  }
  if (collected.size() > kMaxCollectedPlacements) return Fail("too many collected placements");

  std::array<bool, kMaxCollectedPlacements> hidden{};
  bool retry = false;
  // A failed show is returned after the hides, which don't depend on it.
  Result<void> result = ShowUnlisted(game_thread, collected, hidden, retry);

  // One level lookup and one walk per level the unhidden placements name.
  std::array<bool, kMaxCollectedPlacements> walked = hidden;
  for (std::size_t i = 0; i < collected.size(); ++i) {
    if (walked.at(i)) continue;
    std::array<bool, kMaxCollectedPlacements> wanted{};
    for (std::size_t j = i; j < collected.size(); ++j) {
      wanted.at(j) = !walked.at(j) && collected[j].level == collected[i].level;
      walked.at(j) = walked.at(j) || wanted.at(j);
    }
    const Result<void> done =
        HideInLevel(game_thread, collected, std::span(wanted).first(collected.size()), retry);
    if (!done && result) result = done;
  }
  if (!result) return std::unexpected(result.error());
  return retry ? CollectedTriggers::kRetry : CollectedTriggers::kSettled;
}

bool CollectedTriggersHeld() {
  return std::ranges::any_of(Held() | std::views::join,
                             [](const HiddenTrigger& record) { return record.actor != 0; });
}

void ReleaseCollectedTriggers(ue::GameThread game_thread) {
  game_thread.Check();
  if (!Types().group.Ready() || !ArenaGateDeclarations().Ready()) return;  // nothing was hidden
  std::array<bool, kMaxCollectedPlacements> unused{};
  bool busy = false;  // kept for the next load
  if (const Result<void> shown = ShowUnlisted(game_thread, {}, unused, busy); !shown) {
    gml::mod::CurrentHost().Error("collected triggers: {}", shown.error().message);
  }
}

ue::Declarations& CollectedTriggerDeclarations() { return Types().group; }

}  // namespace cvap::cv
