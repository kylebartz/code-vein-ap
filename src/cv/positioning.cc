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

// A placed actor's state, if it is a ground item or a chest.
std::optional<Placement> DescribePlacement(ue::GameThread game_thread, ue::Object actor) {
  const std::optional<PlacementState> ground = PickupPlacement(game_thread, actor);
  const std::optional<PlacementState> state = ground ? ground : ChestPlacement(game_thread, actor);
  if (!state) return std::nullopt;
  const PlacementKind kind = ground ? PlacementKind::kGround : PlacementKind::kChest;
  const ue::Object world = ue::Outer(ue::Outer(actor));  // actor -> level -> world
  return Placement{.key = PlacementKey(ue::ObjectName(world), ue::ObjectName(actor)),
                   .kind = kind,
                   .location = Types().actor.location.Call(game_thread, actor),
                   .state = *state,
                   .distance = 0};
}

// The loaded actor whose placement key is `key`: one walk of the object array.
ue::Object FindAnchor(ue::GameThread game_thread, std::string_view key) {
  const auto& types = Types();
  ue::Object found;
  ue::ForEachObject(game_thread, [&](ue::Object object) {
    if (ue::IsDefaultObject(object) || !types.actor.Is(object)) return true;
    const ue::Object world = ue::Outer(ue::Outer(object));
    if (PlacementKey(ue::ObjectName(world), ue::ObjectName(object)) != key) return true;
    found = object;
    return false;
  });
  return found;
}

// The anchor's state, if it is a ground item or a chest.
std::optional<PlacementState> TargetState(ue::GameThread game_thread, ue::Object anchor) {
  if (std::optional<PlacementState> state = PickupPlacement(game_thread, anchor)) return state;
  return ChestPlacement(game_thread, anchor);
}

std::string Format(Vector v) { return std::format("({:.1f}, {:.1f}, {:.1f})", v.x, v.y, v.z); }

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

  const ue::Object anchor = FindAnchor(game_thread, point.anchor);
  if (!anchor) return Fail(std::format("{}: {} is not loaded here", point.name, point.anchor));
  const Vector anchor_location = types.actor.location.Call(game_thread, anchor);
  const Vector before = types.actor.location.Call(game_thread, *player);

  const Result<Vector> destination = ApproachDestination(point, anchor_location);
  if (!destination) {
    const Vector offset{.x = before.x - anchor_location.x,
                        .y = before.y - anchor_location.y,
                        .z = before.z - anchor_location.z};
    return Fail(std::format("{}; anchor at {}, the player at offset {}",
                            destination.error().message, Format(anchor_location), Format(offset)));
  }

  const std::optional<PlacementState> target_before = TargetState(game_thread, anchor);
  if (!types.actor.set_location.Call(game_thread, *player, *destination, false, {}, true)) {
    return Fail(
        std::format("{}: the game refused the move to {}", point.name, Format(*destination)));
  }
  const Vector after = types.actor.location.Call(game_thread, *player);
  ApproachResult result{
      .anchor = ue::Path(anchor),
      .anchor_location = anchor_location,
      .before = before,
      .destination = *destination,
      .after = after,
      .target_before = target_before,
      .target_after = TargetState(game_thread, anchor),
  };
  if (!Arrived(*destination, after)) {
    return Fail(std::format("{}: the player is at {}, not {}", point.name, Format(after),
                            Format(*destination)));
  }
  return result;
}

}  // namespace cvap::cv
