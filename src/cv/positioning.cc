// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/positioning.h"

#include <array>
#include <cstddef>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/error.h"
#include "cv/approach.h"
#include "cv/flow.h"
#include "cv/grants.h"
#include "cv/modules.h"
#include "cv/player.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

namespace {

// The engine's FHitResult, which K2_SetActorLocation fills in for a sweep: never read here, as
// the move doesn't sweep (UE 4.18, 0x88 bytes; Resolve checks the size).
struct HitResult {
  static constexpr std::string_view kName = "HitResult";
  std::array<std::byte, 0x88> bytes;
};

// Made on first use and never destroyed (ue/declare.h).
struct PositioningTypes {
  ue::Declarations group{"positioning"};

  // The engine's own location calls, as the earlier live moves used them (research/engine.md,
  // "Positions and approach points"): a teleport without a sweep, which moves the actor once.
  struct Actor : ue::Bind {
    explicit Actor(ue::Declarations& g) : Bind(g, "Actor") {}
    ue::MemberFunction<Vector()> location{*this, "K2_GetActorLocation", {}};
    ue::MemberFunction<Rotator()> rotation{*this, "K2_GetActorRotation", {}};
    ue::MemberFunction<bool(Vector, bool, ue::Out<HitResult>, bool)> set_location{
        *this, "K2_SetActorLocation", {"NewLocation", "bSweep", "SweepHitResult", "bTeleport"}};
  } actor{group};
};

PositioningTypes& Types() {
  static auto& types = *new PositioningTypes;
  return types;
}

// The anchor's kind and state, if it is a ground item or a chest.
std::optional<TargetReading> ReadTarget(ue::GameThread game_thread, ue::Object anchor) {
  if (const std::optional<PlacementState> ground = PickupPlacement(game_thread, anchor)) {
    return TargetReading{.kind = PlacementKind::kGround, .state = *ground};
  }
  if (const std::optional<PlacementState> chest = ChestPlacement(game_thread, anchor)) {
    return TargetReading{.kind = PlacementKind::kChest, .state = *chest};
  }
  return std::nullopt;
}

// A placed actor's state, if it is a ground item or a chest.
std::optional<Placement> DescribePlacement(ue::GameThread game_thread, ue::Object actor) {
  const std::optional<TargetReading> target = ReadTarget(game_thread, actor);
  if (!target) return std::nullopt;
  const ue::Object world = ue::Outer(ue::Outer(actor));  // actor -> level -> world
  return Placement{.key = PlacementKey(ue::ObjectName(world), ue::ObjectName(actor)),
                   .kind = target->kind,
                   .location = Types().actor.location.Call(game_thread, actor),
                   .state = target->state,
                   .distance = 0};
}

// The loaded actors a key names: the last one the walk found, and how many it found.
struct Found {
  ue::Object object;
  std::size_t count = 0;
};

struct Actors {
  Found anchor;
  Found arena;
};

// The loaded actors whose placement keys are `anchor` and `arena` (empty: not looked for), each
// counted so that a key naming two is refused: one walk of the object array, to its end.
Actors FindActors(ue::GameThread game_thread, std::string_view anchor, std::string_view arena) {
  const auto& types = Types();
  Actors found;
  ue::ForEachObject(game_thread, [&](ue::Object object) {
    if (ue::IsDefaultObject(object) || !types.actor.Is(object)) return true;
    const ue::Object world = ue::Outer(ue::Outer(object));
    const std::string key = PlacementKey(ue::ObjectName(world), ue::ObjectName(object));
    for (auto [wanted, slot] : {std::pair{anchor, &found.anchor}, std::pair{arena, &found.arena}}) {
      if (wanted.empty() || key != wanted) continue;
      slot->object = object;
      ++slot->count;
    }
    return true;
  });
  return found;
}

// The arena `actor` as `goto` sees it now: which object, and its reflected state.
ArenaObservation ObserveArena(ue::GameThread game_thread, ue::Object actor) {
  return ArenaObservation{.object = actor.Address(),
                          .reading = BossArenaReading(game_thread, actor)};
}

std::string Format(Vector v) { return std::format("({:.1f}, {:.1f}, {:.1f})", v.x, v.y, v.z); }

// Where a refused point's anchor is, the player's offset from it and the guarded arena's reading,
// for a calibration.
std::string Located(Vector anchor, Vector player, const std::optional<ArenaObservation>& arena) {
  const Vector offset{.x = player.x - anchor.x, .y = player.y - anchor.y, .z = player.z - anchor.z};
  return std::format("anchor at {}, the player at offset {}{}", Format(anchor), Format(offset),
                     arena ? ", " + Describe(arena) : "");
}

// The arena a point guards, as the walk found it: its state and its object-array slot; none
// observed for a point that guards no arena.
struct GuardedArena {
  std::optional<ArenaObservation> observed;
  int slot = 0;
};

[[nodiscard]] Result<GuardedArena> ObserveGuardedArena(ue::GameThread game_thread,
                                                       const ApproachPoint& point,
                                                       const Found& arena) {
  if (point.arena.empty()) return GuardedArena{};
  if (const Result<void> unique = CheckUnique(point, point.arena, arena.count); !unique) {
    return std::unexpected(unique.error());
  }
  return GuardedArena{.observed = ObserveArena(game_thread, arena.object),
                      .slot = ue::ObjectIndex(arena.object)};
}

// The guarded arena found again in its slot, without a second walk: empty if the engine destroyed
// it or the point guards none.
std::optional<ArenaObservation> ObserveArenaAgain(ue::GameThread game_thread,
                                                  const GuardedArena& arena) {
  if (!arena.observed) return std::nullopt;
  const ue::Object again = ue::StillAt(game_thread, arena.slot, ue::Object(arena.observed->object));
  if (!again) return std::nullopt;
  return ObserveArena(game_thread, again);
}

// The modules that describe placements, whose refusal must not read as an empty field.
[[nodiscard]] Result<void> PlacementsReady() {
  if (Result<void> ready = PickupDeclarations().Ready(); !ready) return ready;
  return ChestDeclarations().Ready();
}

[[nodiscard]] Result<ue::Object> CurrentPlayer(ue::GameThread game_thread) {
  if (const Result<void> ready = Types().group.Ready(); !ready) {
    return std::unexpected(ready.error());
  }
  if (const Result<void> offline = RequireOfflineField(game_thread); !offline) {
    return std::unexpected(offline.error());
  }
  const Result<Player> player = Player::Find(game_thread);
  if (!player) return std::unexpected(player.error());
  if (!*player) return Fail("no player character");
  return player->Character();
}

}  // namespace

ue::Declarations& PositioningDeclarations() { return Types().group; }

Result<PlayerPosition> ReadPlayerPosition(ue::GameThread game_thread) {
  const Result<ue::Object> player = CurrentPlayer(game_thread);
  if (!player) return std::unexpected(player.error());
  const auto& types = Types();
  return PlayerPosition{.character = ue::ObjectName(*player),
                        .world = ue::ObjectName(ue::Outer(ue::Outer(*player))),
                        .location = types.actor.location.Call(game_thread, *player),
                        .rotation = types.actor.rotation.Call(game_thread, *player)};
}

Result<std::vector<Placement>> NearbyPlacements(ue::GameThread game_thread, float radius,
                                                std::size_t limit) {
  if (const Result<void> ready = PlacementsReady(); !ready) {
    return std::unexpected(ready.error());
  }
  const Result<ue::Object> player = CurrentPlayer(game_thread);
  if (!player) return std::unexpected(player.error());
  const Vector origin = Types().actor.location.Call(game_thread, *player);

  std::vector<Placement> placements;
  ue::ForEachObject(game_thread, [&](ue::Object object) {
    if (ue::IsDefaultObject(object)) return true;
    if (std::optional<Placement> placement = DescribePlacement(game_thread, object)) {
      placements.push_back(*std::move(placement));
    }
    return true;
  });
  return Nearest(std::move(placements), origin, radius, limit);
}

Result<ApproachResult> Approach(ue::GameThread game_thread, const ApproachPoint& point) {
  const auto& types = Types();
  if (const Result<void> ready = GrantReady(game_thread); !ready) {
    return std::unexpected(ready.error());
  }
  const Result<ue::Object> player = CurrentPlayer(game_thread);
  if (!player) return std::unexpected(player.error());

  const Actors actors = FindActors(game_thread, point.anchor, point.arena);
  if (const Result<void> unique = CheckUnique(point, point.anchor, actors.anchor.count); !unique) {
    return std::unexpected(unique.error());
  }
  const ue::Object anchor = actors.anchor.object;
  const Result<GuardedArena> arena = ObserveGuardedArena(game_thread, point, actors.arena);
  if (!arena) return std::unexpected(arena.error());
  const std::optional<ArenaObservation>& arena_before = arena->observed;
  const Vector anchor_location = types.actor.location.Call(game_thread, anchor);
  const Vector before = types.actor.location.Call(game_thread, *player);

  const Result<Vector> destination = ApproachDestination(point, anchor_location);
  if (!destination) {
    return Fail(std::format("{}; {}", destination.error().message,
                            Located(anchor_location, before, arena_before)));
  }

  const std::optional<TargetReading> target_before = ReadTarget(game_thread, anchor);
  if (const Result<void> target = CheckTargetBefore(point, target_before); !target) {
    return std::unexpected(target.error());
  }
  if (const Result<void> guarded = CheckArenaBefore(point, arena_before); !guarded) {
    return std::unexpected(guarded.error());
  }
  if (!types.actor.set_location.Call(game_thread, *player, *destination, false, {}, true)) {
    return Fail(
        std::format("{}: the game refused the move to {}", point.name, Format(*destination)));
  }
  const Vector after = types.actor.location.Call(game_thread, *player);
  const std::optional<TargetReading> target_after = ReadTarget(game_thread, anchor);
  const std::optional<ArenaObservation> arena_after = ObserveArenaAgain(game_thread, *arena);
  // Each failure after the move says where the player went and what the target and arena read as.
  const std::string arena_evidence =
      arena_before
          ? std::format("; {} before, {} after", Describe(arena_before), Describe(arena_after))
          : "";
  const std::string evidence = std::format(
      "moved from {} to {} (asked {}); target {} before, {} after{}", Format(before), Format(after),
      Format(*destination), Describe(target_before), Describe(target_after), arena_evidence);
  if (const Result<void> target = CheckTargetAfter(point, target_before, target_after); !target) {
    return Fail(std::format("{}; {}", target.error().message, evidence));
  }
  if (const Result<void> guarded = CheckArenaAfter(point, arena_before, arena_after); !guarded) {
    return Fail(std::format("{}; {}", guarded.error().message, evidence));
  }
  if (!Arrived(*destination, after)) {
    return Fail(std::format("{}: the player didn't arrive; {}", point.name, evidence));
  }
  return ApproachResult{.anchor = ue::Path(anchor),
                        .anchor_location = anchor_location,
                        .before = before,
                        .destination = *destination,
                        .after = after,
                        .target_before = target_before,
                        .target_after = target_after};
}

}  // namespace cvap::cv
