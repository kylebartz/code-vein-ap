// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/arena_gate.h"

#include <array>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "gml/mod.h"

#include "base/entry.h"
#include "base/error.h"
#include "base/memory.h"
#include "base/timing.h"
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
// read live as the name before the block in #119's window B2).
constexpr std::string_view kCookedProfile = "GEZ_BossWall_OverlapPawn";
// The name a brush's profile reads after SetCollisionResponseToChannel (UCollisionProfile's
// CustomCollisionProfileName; read live after the block in B2).
constexpr std::string_view kCustomProfile = "Custom";

// The most entries the level's actor array may have before the lookup refuses it: each entry is
// checked as a live object (ue::FindLevelActor), about a microsecond each. Not yet measured
// against St02_Underpass_Enemy's count in the game (#121); dev builds log the count and the time.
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

// The brush this module closed, by slot, with the arena it gates and the profile it had. Plain
// data in the host's state, so a later load of the DLL still opens a brush an earlier one closed
// (docs/standards/hot-reload.md); it is checked against the game before any use (HeldNow), and
// cleared once opened or gone. One record, whatever the fields.
struct HeldGate {
  bool held = false;
  int32_t area_slot = -1;
  memory::Address area = 0;
  int32_t brush_slot = -1;
  memory::Address brush = 0;
  ue::FName original;
};

HeldGate& Held() {
  if (auto* held = gml::mod::CurrentHost().State<HeldGate>("cvap.arena-gate.held.v1");
      held != nullptr) {
    return *held;
  }
  static HeldGate local;  // no host state (the tests' host): this load only
  return local;
}

// The last arena found, by slot, so a deferred attempt in the same level doesn't walk it again.
// A cache only: checked with StillAt and the rule before use.
struct CachedArena {
  int32_t slot = -1;
  ue::Object area;
};
CachedArena cached;
bool release_queued = false;

}  // namespace

// Static, outside the anonymous namespace: the lambda it hands to std::function would otherwise
// put the folder-dependent namespace's name in the release DLL (cmake/package.cmake).
static Result<ue::Object> FindArenaActor(ue::GameThread game_thread, ue::Object level,
                                         std::string_view defeat_symbol) {
#ifdef CVAP_DEV
  const timing::Clock::time_point start = timing::Clock::now();
#endif
  const Result<ue::Object> found =
      ue::FindLevelActor(game_thread, level, kMaxLevelActors,
                         [&](ue::Object actor) { return IsBossArena(actor, defeat_symbol); });
#ifdef CVAP_DEV
  gml::mod::CurrentHost().Info("arena gate: walked {} ({} actors) in {}", ue::Path(level),
                               ue::LevelActorCount(level).value_or(-1),
                               timing::Describe(timing::Clock::now() - start));
#endif
  return found;
}

// The streaming level of the arena's package; static, as FindArenaActor.
static Result<StreamedLevel> ArenaLevel(ue::GameThread game_thread, std::string_view package) {
  return FindStreamedLevel(game_thread,
                           [&](ue::FName name) { return ue::NameIs(name, package) == true; });
}

namespace {

// The arena of `rule` in `level`: the cached one if it is still there, else from a walk.
Result<ue::Object> ArenaIn(ue::GameThread game_thread, ue::Object level,
                           std::string_view defeat_symbol) {
  const ue::Object area = ue::StillAt(game_thread, cached.slot, cached.area);
  if (area && ue::Outer(area) == level && IsBossArena(area, defeat_symbol)) return area;
  cached = {};
  const Result<ue::Object> found = FindArenaActor(game_thread, level, defeat_symbol);
  if (found && *found) cached = {.slot = ue::ObjectIndex(*found), .area = *found};
  return found;
}

// The rule's arena's brush: its AreaActivate volume, in the arena's level, and the volume's root.
Result<ue::Object> ArenaBrush(ue::GameThread game_thread, ue::Object area) {
  const GateTypes& types = Types();
  const ue::Object volume = BossArenaTrigger(area);
  if (!types.trigger_volume.Is(volume) || ue::Outer(volume) != ue::Outer(area)) {
    return Fail(
        std::format("{}'s AreaActivate isn't a trigger volume of its level", ue::Path(area)));
  }
  const ue::Object brush = types.actor.root.Call(game_thread, volume);
  if (!types.brush_component.Is(brush) || ue::Outer(brush) != volume) {
    return Fail(std::format("{}'s root isn't its own brush component", ue::Path(volume)));
  }
  return brush;
}

// The rule's arena in the loaded world, or why there is none.
struct Found {
  ue::Object area;
  ue::Object brush;
};
Result<std::variant<Found, ArenaGate>> FindArena(ue::GameThread game_thread,
                                                 const ArenaGateRule& rule) {
  const Result<StreamedLevel> level = ArenaLevel(game_thread, rule.package);
  if (!level) return std::unexpected(level.error());
  if (!level->listed) return ArenaGate::kNoLevel;
  if (!level->level) return ArenaGate::kNotLoaded;  // no walk: the level isn't there yet

  const Result<ue::Object> area = ArenaIn(game_thread, level->level, rule.defeat_symbol);
  if (!area) return std::unexpected(area.error());
  // A loaded level without it: the AP layer doesn't retry, though a new connection or character
  // asks once more.
  if (!*area) return ArenaGate::kAbsent;
  const Result<ue::Object> brush = ArenaBrush(game_thread, *area);
  if (!brush) return std::unexpected(brush.error());
  return Found{.area = *area, .brush = *brush};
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

// A brush's collision as the gate reads it: its profile's name, object type, collision kind and
// Pawn response.
struct Collision {
  ue::FName profile;
  CollisionChannel type{};
  CollisionEnabled enabled{};
  CollisionResponse pawn{};

  [[nodiscard]] bool Is(std::string_view name, CollisionResponse response) const {
    return ue::NameIs(profile, name) == true && type == CollisionChannel::kWorldStatic &&
           enabled == CollisionEnabled::kQueryOnly && pawn == response;
  }
  [[nodiscard]] bool Cooked() const { return Is(kCookedProfile, CollisionResponse::kOverlap); }
  // As Close leaves it: the engine's Custom profile a per-channel change gives (#119's B2), Pawn
  // Block, the cooked type and kind. Anything else (another profile that blocks pawns, say) is
  // someone else's.
  [[nodiscard]] bool Closed() const { return Is(kCustomProfile, CollisionResponse::kBlock); }
  [[nodiscard]] std::string Describe() const {
    return std::format("profile {}, type {}, enabled {}, Pawn {}", profile.Text(),
                       static_cast<int>(type), static_cast<int>(enabled), static_cast<int>(pawn));
  }
};

Collision ReadCollision(ue::GameThread game_thread, ue::Object brush) {
  const auto& primitive = Types().primitive;
  return {.profile = primitive.profile.Call(game_thread, brush),
          .type = primitive.object_type.Call(game_thread, brush),
          .enabled = primitive.enabled.Call(game_thread, brush),
          .pawn = primitive.response.Call(game_thread, brush, CollisionChannel::kPawn)};
}

// Puts back the profile the brush had, and checks it reads as cooked again.
Result<Collision> PutBack(ue::GameThread game_thread, ue::Object brush, ue::FName original) {
  Types().primitive.set_profile.Call(game_thread, brush, original);
  const Collision after = ReadCollision(game_thread, brush);
  if (!after.Cooked()) {
    return Fail(std::format("{} read {} after its profile was put back", ue::Path(brush),
                            after.Describe()));
  }
  return after;
}

// The held brush, if the record still describes the game: both slots still hold their objects,
// the arena is a boss arena whose trigger's root is the brush, the original name is the cooked
// one, and the brush reads as Close left it. Otherwise the record is dropped, touching nothing.
ue::Object HeldNow(ue::GameThread game_thread) {
  HeldGate& held = Held();
  if (!held.held) return {};
  const ue::Object area = ue::StillAt(game_thread, held.area_slot, ue::Object(held.area));
  const ue::Object brush = ue::StillAt(game_thread, held.brush_slot, ue::Object(held.brush));
  const Result<ue::Object> own = area ? ArenaBrush(game_thread, area) : Fail("no arena");
  if (!brush || BossArenaIdle(area) == std::nullopt || !own || *own != brush ||
      ue::NameIs(held.original, kCookedProfile) != true) {
    held = {};  // gone with its level, whose next load is cooked
    return {};
  }
  return brush;
}

Result<ArenaGate> Close(ue::GameThread game_thread, const Found& found) {
  const auto& primitive = Types().primitive;
  if (const ue::Object brush = HeldNow(game_thread)) {
    if (brush != found.brush) return Fail("another arena's trigger is still closed");
    if (const Collision now = ReadCollision(game_thread, brush); !now.Closed()) {
      Held() = {};
      return Fail(std::format("{} reads {}, changed by something else, so it is left alone",
                              ue::Path(brush), now.Describe()));
    }
    return ArenaGate::kClosed;
  }
  if (BossArenaIdle(found.area) != true) return ArenaGate::kInFight;
  // Something else's change (another mod, a custom response) is left alone.
  const Collision before = ReadCollision(game_thread, found.brush);
  if (!before.Cooked()) {
    return Fail(std::format("{} reads {}, not as cooked, so it is left alone",
                            ue::Path(found.brush), before.Describe()));
  }
  const Result<bool> occupied = Occupied(game_thread, ue::Outer(found.brush));
  if (!occupied) return std::unexpected(occupied.error());
  if (*occupied) return ArenaGate::kOccupied;

  primitive.set_response.Call(game_thread, found.brush, CollisionChannel::kPawn,
                              CollisionResponse::kBlock);
  const Collision after = ReadCollision(game_thread, found.brush);
  if (!after.Closed()) {
    const Result<Collision> back = PutBack(game_thread, found.brush, before.profile);
    if (!back) return std::unexpected(back.error());
    return Fail(std::format("{} read {} after the block, so it was put back", ue::Path(found.brush),
                            after.Describe()));
  }
  Held() = {.held = true,
            .area_slot = ue::ObjectIndex(found.area),
            .area = found.area.Address(),
            .brush_slot = ue::ObjectIndex(found.brush),
            .brush = found.brush.Address(),
            .original = before.profile};
  gml::mod::CurrentHost().Info("arena gate: closed {}: {} -> {}", ue::Path(found.brush),
                               before.Describe(), after.Describe());
  return ArenaGate::kClosed;
}

// Opens what this module closed, if it is still there and still as left.
Result<void> Open(ue::GameThread game_thread) {
  WatchArenaBrush(game_thread, {});
  const ue::Object brush = HeldNow(game_thread);
  if (!brush) return {};
  const ue::FName original = std::exchange(Held(), {}).original;
  const Collision before = ReadCollision(game_thread, brush);
  if (!before.Closed()) {
    return Fail(std::format("{} reads {}, changed by something else, so it is left alone",
                            ue::Path(brush), before.Describe()));
  }
  const Result<Collision> after = PutBack(game_thread, brush, original);
  if (!after) return std::unexpected(after.error());
  gml::mod::CurrentHost().Info("arena gate: opened {}: {} -> {}", ue::Path(brush),
                               before.Describe(), after->Describe());
  return {};
}

}  // namespace

ue::Declarations& ArenaGateDeclarations() { return Types().group; }

Result<StreamedLevel> FindStreamedLevel(ue::GameThread game_thread,
                                        const std::function<bool(ue::FName package)>& matches) {
  const GateTypes& types = Types();
  const Result<ue::Object> world = GameWorld(game_thread);
  if (!world) return std::unexpected(world.error());
  if (!*world) return StreamedLevel{};
  for (const ue::Object streaming : types.world.streaming_levels.Read(*world)) {
    if (!types.streaming.Is(streaming) ||
        !matches(types.streaming.package.Call(game_thread, streaming))) {
      continue;
    }
    return StreamedLevel{.listed = true, .level = types.streaming.loaded_level.Read(streaming)};
  }
  return StreamedLevel{};
}

ue::FName CollisionProfileName(ue::GameThread game_thread, ue::Object component) {
  return Types().primitive.profile.Call(game_thread, component);
}

Result<ArenaGate> SetArenaGate(ue::GameThread game_thread, const ArenaGateRule& rule, bool closed) {
  game_thread.Check();
  if (const Result<void> ready = Types().group.Ready(); !ready) {
    return std::unexpected(ready.error());
  }
  if (!closed) {
    const Result<void> opened = Open(game_thread);
    if (!opened) return std::unexpected(opened.error());
    return ArenaGate::kOpen;
  }
  const auto found = FindArena(game_thread, rule);
  if (!found) return std::unexpected(found.error());
  if (const auto* gate = std::get_if<ArenaGate>(&*found)) return *gate;
  const auto& arena = std::get<Found>(*found);
  const auto result = Close(game_thread, arena);
  if (result && *result == ArenaGate::kClosed) {
    entry::Run("watching the closed arena", [&] { WatchArenaBrush(game_thread, arena.brush); });
  }
  return result;
}

bool ArenaGateHeld() { return Held().held; }

Result<bool> TakeArenaDenial(ue::GameThread game_thread) {
  const auto& held = Held();
  if (!held.held) {
    DropArenaDenial(game_thread);
    return false;
  }
  const auto brush = ue::StillAt(game_thread, held.brush_slot, ue::Object(held.brush));
  const auto contact = ConsumeArenaContact(game_thread, brush);
  if (!contact || !*contact) return contact;
  const auto area = ue::StillAt(game_thread, held.area_slot, ue::Object(held.area));
  if (!area || BossArenaIdle(area) != true) return false;
  const auto own = ArenaBrush(game_thread, area);
  if (!own) return std::unexpected(own.error());
  return *own == brush && ReadCollision(game_thread, brush).Closed();
}

void ReleaseArenaGate(ue::GameThread game_thread) {
  game_thread.Check();
  if (!Types().group.Ready()) return;  // nothing was closed
  if (const Result<void> opened = Open(game_thread); !opened) {
    gml::mod::CurrentHost().Error("arena gate: {}", opened.error().message);
  }
}

#ifdef CVAP_DEV
Result<int> CheckLevelActorLookup(ue::GameThread game_thread) {
  if (const Result<void> ready = Types().group.Ready(); !ready) {
    return std::unexpected(ready.error());
  }
  int checked = 0;
  Result<void> result;
  // std-exception: performance -- the bosses suite's walk, the reference the lookup is checked
  // against.
  ue::ForEachObject(game_thread, [&](ue::Object object) {
    if (BossArenaIdle(object) == std::nullopt || ue::IsDefaultObject(object)) return true;
    const ue::Object level = ue::Outer(object);
    const Result<ue::Object> found = ue::FindLevelActor(
        game_thread, level, kMaxLevelActors, [&](ue::Object actor) { return actor == object; });
    if (!found || *found != object) {
      result = Fail(std::format("{} isn't found in its level's actors: {}", ue::Path(object),
                                found ? "not listed" : found.error().message));
      return false;
    }
    gml::mod::CurrentHost().Info("bosses: {} found in {} ({} actors)", ue::Path(object),
                                 ue::Path(level), ue::LevelActorCount(level).value_or(-1));
    ++checked;
    return true;
  });
  if (!result) return std::unexpected(result.error());
  return checked;
}
#endif

void OnArenaGateTick(ue::GameThread game_thread) {
  const HeldGate& held = Held();
  if (!held.held || release_queued) return;
  // O(1): the held arena's and brush's slots and the arena's three fields. A record gone from
  // the game is dropped by the next HeldNow, at an open or a close.
  const ue::Object area = ue::StillAt(game_thread, held.area_slot, ue::Object(held.area));
  if (!area || !ue::StillAt(game_thread, held.brush_slot, ue::Object(held.brush))) return;
  const auto idle = BossArenaIdle(area);
  if (idle == true) {
    entry::Run("tracking arena contact", [&] { OnArenaContactTick(game_thread); });
    return;
  }
  if (!idle) return;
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
