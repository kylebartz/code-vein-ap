// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/arena_gate.h"

#include <array>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

#include "gml/mod.h"

#include "base/error.h"
#include "cv/instance.h"
#include "cv/modules.h"
#include "cv/partner.h"
#include "cv/player.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

// The engine's collision enums (Dumper-7 SDK, Engine_structs.hpp), the values the gate uses.
enum class CollisionChannel : uint8_t { kWorldStatic = 0, kPawn = 2 };
enum class CollisionResponse : uint8_t { kOverlap = 1, kBlock = 2 };
enum class CollisionEnabled : uint8_t { kQueryOnly = 1 };

}  // namespace cvap::cv

template <>
struct cvap::ue::GameEnum<cvap::cv::CollisionChannel> {
  using E = cvap::cv::CollisionChannel;
  static constexpr std::string_view kName = "ECollisionChannel";
  static constexpr std::array<EnumValueName<E>, 2> kValues = {
      {{E::kWorldStatic, "ECC_WorldStatic"}, {E::kPawn, "ECC_Pawn"}}};
};

template <>
struct cvap::ue::GameEnum<cvap::cv::CollisionResponse> {
  using E = cvap::cv::CollisionResponse;
  static constexpr std::string_view kName = "ECollisionResponse";
  static constexpr std::array<EnumValueName<E>, 2> kValues = {
      {{E::kOverlap, "ECR_Overlap"}, {E::kBlock, "ECR_Block"}}};
};

template <>
struct cvap::ue::GameEnum<cvap::cv::CollisionEnabled> {
  using E = cvap::cv::CollisionEnabled;
  static constexpr std::string_view kName = "ECollisionEnabled";
  static constexpr std::array<EnumValueName<E>, 1> kValues = {{{E::kQueryOnly, "QueryOnly"}}};
};

namespace cvap::cv {

namespace {

// The cooked profile of Oliver's AreaActivate brush (St02_Underpass_Enemy.umap's BrushComponent0,
// read live as the name before the block in #119's windows B and B2).
constexpr std::string_view kCookedProfile = "GEZ_BossWall_OverlapPawn";
// The name a brush's profile reads after SetCollisionResponseToChannel (UCollisionProfile's
// CustomCollisionProfileName; read live after the block in B2).
constexpr std::string_view kCustomProfile = "Custom";

// The most entries the level's actor array may have before the lookup refuses it: each entry is
// checked as a live object (ue::FindLevelActor), about a microsecond each. Not yet measured
// against St02_Underpass_Enemy's count in the game (#121).
constexpr int kMaxLevelActors = 8192;

// Made on first use and never destroyed (ue/declare.h).
struct GateTypes {
  ue::Declarations group{"arena gate"};

  struct World : ue::Bind {
    explicit World(ue::Declarations& g) : Bind(g, "World") {}
    ue::Field<ue::TArray<ue::Object>> streaming_levels{*this, "StreamingLevels"};
  } world{group};

  struct LevelStreaming : ue::Bind {
    explicit LevelStreaming(ue::Declarations& g) : Bind(g, "LevelStreaming") {}
    ue::Field<ue::Object> loaded_level{*this, "LoadedLevel"};
    ue::MemberFunction<ue::FName()> package{*this, "GetWorldAssetPackageFName", {}};
  } streaming{group};

  // The arena's trigger: the one BossAreaBase member only the gate reads (cv/bosses.cc has the
  // others).
  struct BossAreaBase : ue::Bind {
    explicit BossAreaBase(ue::Declarations& g) : Bind(g, "BossAreaBase") {}
    ue::Field<ue::Object> trigger{*this, "AreaActivate"};
  } area{group};

  struct Actor : ue::Bind {
    explicit Actor(ue::Declarations& g) : Bind(g, "Actor") {}
    ue::MemberFunction<ue::Object()> root{*this, "K2_GetRootComponent", {}};
    ue::MemberFunction<bool(ue::Object other)> overlapping{*this, "IsOverlappingActor", {"Other"}};
  } actor{group};

  ue::Bind trigger_volume{group, "TriggerVolume"};
  ue::Bind brush_component{group, "BrushComponent"};

  struct PrimitiveComponent : ue::Bind {
    explicit PrimitiveComponent(ue::Declarations& g) : Bind(g, "PrimitiveComponent") {}
    ue::MemberFunction<CollisionResponse(CollisionChannel)> response{
        *this, "GetCollisionResponseToChannel", {"Channel"}};
    ue::MemberFunction<void(CollisionChannel, CollisionResponse)> set_response{
        *this, "SetCollisionResponseToChannel", {"Channel", "NewResponse"}};
    ue::MemberFunction<ue::FName()> profile{*this, "GetCollisionProfileName", {}};
    ue::MemberFunction<void(ue::FName)> set_profile{
        *this, "SetCollisionProfileName", {"InCollisionProfileName"}};
    ue::MemberFunction<CollisionChannel()> object_type{*this, "GetCollisionObjectType", {}};
    ue::MemberFunction<CollisionEnabled()> enabled{*this, "GetCollisionEnabled", {}};
  } primitive{group};
};

GateTypes& Types() {
  static auto& types = *new GateTypes;
  return types;
}

// The brush this module closed, by slot, with the arena it gates and the profile it had: plain
// data for this load of the DLL. ReleaseArenaGate opens it before an unload.
struct Held {
  int area_slot = -1;
  ue::Object area;
  int brush_slot = -1;
  ue::Object brush;
  ue::FName original;
};
std::optional<Held> held;
bool release_queued = false;

}  // namespace

// Static, outside the anonymous namespace: the lambda it hands to std::function would otherwise
// put the folder-dependent namespace's name in the release DLL (cmake/package.cmake).
static Result<ue::Object> FindArenaActor(ue::GameThread game_thread, ue::Object level,
                                         std::string_view defeat_symbol) {
  return ue::FindLevelActor(game_thread, level, kMaxLevelActors,
                            [&](ue::Object actor) { return IsBossArena(actor, defeat_symbol); });
}

namespace {

// The rule's arena in the loaded world, or why there is none.
struct Found {
  ue::Object area;
  ue::Object brush;
};
Result<std::variant<Found, ArenaGate>> FindArena(ue::GameThread game_thread,
                                                 const ArenaGateRule& rule) {
  const GateTypes& types = Types();
  const Result<ue::Object> world = GameWorld(game_thread);
  if (!world) return std::unexpected(world.error());
  if (!*world) return ArenaGate::kNoLevel;

  ue::Object level;
  bool listed = false;
  for (const ue::Object streaming : types.world.streaming_levels.Read(*world)) {
    if (!types.streaming.Is(streaming)) continue;
    if (ue::NameIs(types.streaming.package.Call(game_thread, streaming), rule.package) != true) {
      continue;
    }
    listed = true;
    level = types.streaming.loaded_level.Read(streaming);
    break;
  }
  if (!listed) return ArenaGate::kNoLevel;
  if (!level) return ArenaGate::kNotLoaded;

  const Result<ue::Object> area = FindArenaActor(game_thread, level, rule.defeat_symbol);
  if (!area) return std::unexpected(area.error());
  if (!*area) return ArenaGate::kNotLoaded;

  // The trigger is the arena's AreaActivate volume in the same level, and the brush its root.
  const ue::Object volume = types.area.trigger.Read(*area);
  if (!types.trigger_volume.Is(volume) || ue::Outer(volume) != level) {
    return Fail(
        std::format("{}'s AreaActivate isn't a trigger volume of its level", ue::Path(*area)));
  }
  const ue::Object brush = types.actor.root.Call(game_thread, volume);
  if (!types.brush_component.Is(brush) || ue::Outer(brush) != volume) {
    return Fail(std::format("{}'s root isn't its own brush component", ue::Path(volume)));
  }
  return Found{.area = *area, .brush = brush};
}

// The pawns the gate can see: the player, and the partner if one is spawned.
Result<bool> Occupied(ue::GameThread game_thread, ue::Object volume) {
  const GateTypes& types = Types();
  const Result<Player> player = Player::Find(game_thread);
  if (!player) return std::unexpected(player.error());
  if (!player->Character()) return Fail("no player character");
  if (types.actor.overlapping.Call(game_thread, volume, player->Character())) return true;
  const Result<std::optional<PartnerReading>> partner = ReadPartner(game_thread);
  if (!partner) return std::unexpected(partner.error());
  return *partner && (*partner)->instance &&
         types.actor.overlapping.Call(game_thread, volume, (*partner)->instance);
}

bool AsCooked(ue::GameThread game_thread, ue::Object brush) {
  const auto& primitive = Types().primitive;
  return ue::NameIs(primitive.profile.Call(game_thread, brush), kCookedProfile) == true &&
         primitive.object_type.Call(game_thread, brush) == CollisionChannel::kWorldStatic &&
         primitive.enabled.Call(game_thread, brush) == CollisionEnabled::kQueryOnly &&
         primitive.response.Call(game_thread, brush, CollisionChannel::kPawn) ==
             CollisionResponse::kOverlap;
}

// Whether the brush reads as Close left it: the engine's Custom profile a per-channel change
// gives (#119's B2), Pawn Block, and the cooked object type and collision kind. Anything else
// (another profile that blocks pawns, say) is someone else's.
bool AsClosed(ue::GameThread game_thread, ue::Object brush) {
  const auto& primitive = Types().primitive;
  return ue::NameIs(primitive.profile.Call(game_thread, brush), kCustomProfile) == true &&
         primitive.object_type.Call(game_thread, brush) == CollisionChannel::kWorldStatic &&
         primitive.enabled.Call(game_thread, brush) == CollisionEnabled::kQueryOnly &&
         primitive.response.Call(game_thread, brush, CollisionChannel::kPawn) ==
             CollisionResponse::kBlock;
}

// Puts back the profile the brush had, and checks it: its name and Pawn's Overlap again.
Result<void> PutBack(ue::GameThread game_thread, ue::Object brush, ue::FName original) {
  const auto& primitive = Types().primitive;
  primitive.set_profile.Call(game_thread, brush, original);
  if (!AsCooked(game_thread, brush)) {
    return Fail(
        std::format("{} didn't read as cooked after its profile was put back", ue::Path(brush)));
  }
  return {};
}

Result<ArenaGate> Close(ue::GameThread game_thread, const Found& found) {
  const auto& primitive = Types().primitive;
  if (held) {
    if (held->brush == found.brush) return ArenaGate::kClosed;
    return Fail("another arena's trigger is still closed");
  }
  if (BossArenaIdle(found.area) != true) return ArenaGate::kInFight;
  const ue::Object volume = ue::Outer(found.brush);
  // Something else's change (another mod, a custom response) is left alone.
  if (!AsCooked(game_thread, found.brush)) {
    return Fail(std::format("{} isn't as cooked, so it is left alone", ue::Path(found.brush)));
  }
  const Result<bool> occupied = Occupied(game_thread, volume);
  if (!occupied) return std::unexpected(occupied.error());
  if (*occupied) return ArenaGate::kOccupied;

  const ue::FName original = primitive.profile.Call(game_thread, found.brush);
  primitive.set_response.Call(game_thread, found.brush, CollisionChannel::kPawn,
                              CollisionResponse::kBlock);
  if (!AsClosed(game_thread, found.brush)) {
    const Result<void> back = PutBack(game_thread, found.brush, original);
    if (!back) return std::unexpected(back.error());
    return Fail(std::format("{} didn't block pawns after the change, so it was put back",
                            ue::Path(found.brush)));
  }
  held = Held{.area_slot = ue::ObjectIndex(found.area),
              .area = found.area,
              .brush_slot = ue::ObjectIndex(found.brush),
              .brush = found.brush,
              .original = original};
  return ArenaGate::kClosed;
}

// Opens what this module closed, if it is still there and still as left.
Result<void> Open(ue::GameThread game_thread) {
  if (!held) return {};
  const Held was = *std::exchange(held, std::nullopt);
  const ue::Object brush = ue::StillAt(game_thread, was.brush_slot, was.brush);
  if (!brush) return {};  // gone with its level, and the level's next load is cooked
  if (!AsClosed(game_thread, brush)) {
    return Fail(
        std::format("{} was changed by something else, so it is left alone", ue::Path(brush)));
  }
  return PutBack(game_thread, brush, was.original);
}

}  // namespace

ue::Declarations& ArenaGateDeclarations() { return Types().group; }

Result<ArenaGate> SetArenaGate(ue::GameThread game_thread, const ArenaGateRule& rule, bool closed) {
  game_thread.Check();
  if (!closed) {
    const Result<void> opened = Open(game_thread);
    if (!opened) return std::unexpected(opened.error());
    return ArenaGate::kOpen;
  }
  if (const Result<void> ready = Types().group.Ready(); !ready) {
    return std::unexpected(ready.error());
  }
  const auto found = FindArena(game_thread, rule);
  if (!found) return std::unexpected(found.error());
  if (const auto* gate = std::get_if<ArenaGate>(&*found)) return *gate;
  return Close(game_thread, std::get<Found>(*found));
}

bool ArenaGateHeld() { return held.has_value(); }

void ReleaseArenaGate(ue::GameThread game_thread) {
  game_thread.Check();
  if (const Result<void> opened = Open(game_thread); !opened) {
    gml::mod::CurrentHost().Error("arena gate: {}", opened.error().message);
  }
}

#ifdef CVAP_DEV
Result<int> CheckLevelActorLookup(ue::GameThread game_thread) {
  const GateTypes& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) return std::unexpected(ready.error());
  int checked = 0;
  Result<void> result;
  // std-exception: performance -- the bosses suite's walk, the reference the lookup is checked
  // against.
  ue::ForEachObject(game_thread, [&](ue::Object object) {
    if (!types.area.Is(object) || ue::IsDefaultObject(object)) return true;
    const Result<ue::Object> found =
        ue::FindLevelActor(game_thread, ue::Outer(object), kMaxLevelActors,
                           [&](ue::Object actor) { return actor == object; });
    if (!found || *found != object) {
      result = Fail(std::format("{} isn't found in its level's actors: {}", ue::Path(object),
                                found ? "not listed" : found.error().message));
      return false;
    }
    ++checked;
    return true;
  });
  if (!result) return std::unexpected(result.error());
  return checked;
}
#endif

void OnArenaGateTick(ue::GameThread game_thread) {
  if (!held || release_queued) return;
  // O(1): the held arena's slot and three fields. Its level gone takes the brush with it.
  const ue::Object area = ue::StillAt(game_thread, held->area_slot, held->area);
  if (!area || !ue::StillAt(game_thread, held->brush_slot, held->brush)) {
    held.reset();
    return;
  }
  if (BossArenaIdle(area) == true) return;
  // A fight began behind a closed trigger, which B2 never saw: the trigger goes back to vanilla.
  release_queued = ue::QueueOnGameThread("arena gate: release", [](ue::GameThread thread) {
                     release_queued = false;
                     gml::mod::CurrentHost().Error(
                         "arena gate: the arena became active while closed; opening it");
                     ReleaseArenaGate(thread);
                     return ue::Step::kDone;
                   }).has_value();
}

}  // namespace cvap::cv
