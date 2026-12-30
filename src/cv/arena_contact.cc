// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/arena_contact.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <expected>
#include <string_view>
#include <utility>

#include "gml/mod.h"

#include "base/entry.h"
#include "base/error.h"
#include "base/memory.h"
#include "base/timing.h"
#include "cv/approach.h"
#include "cv/arena_gate.h"
#include "cv/modules.h"
#include "cv/player.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

// The Steam SDK's HitResult normals and trace ends have FVector's three floats,
// but Resolve checks the reflected struct names too (research/bosses.md, E).
struct VectorNetQuantizeNormal {
  static constexpr std::string_view kName = "Vector_NetQuantizeNormal";
  Vector value;
};
struct VectorNetQuantize {
  static constexpr std::string_view kName = "Vector_NetQuantize";
  Vector value;
};

namespace {

float Dot(Vector a, Vector b) { return (a.x * b.x) + (a.y * b.y) + (a.z * b.z); }
Vector Difference(Vector a, Vector b) { return {.x = a.x - b.x, .y = a.y - b.y, .z = a.z - b.z}; }

// Reject glancing input and floating-point noise (E's straight input had a lateral
// component of 7e-7). The angular margin still needs live slide and corner controls.
bool Into(Vector motion, Vector normal) {
  const float length = Dot(motion, motion);
  return std::isfinite(length) && Dot(motion, normal) < -0.1F * std::sqrt(length);
}

bool Wall(Vector normal) {
  return std::abs(Dot(normal, normal) - 1.0F) < 0.02F && std::abs(normal.z) < 0.5F;
}

}  // namespace

bool ArenaContact::Deny(const ArenaSweep& hit) {
  if (latched || !hit.moved || !hit.blocking || hit.penetrating) return false;
  if (!std::isfinite(hit.time) || hit.time < 0 || hit.time > 1) return false;
  const Vector face = hit.impact_normal;
  if (!Wall(face) || !Wall(hit.normal) || Dot(hit.normal, face) < 0.8F ||
      !Into(Difference(hit.to, hit.from), face) || !Into(hit.input, face) ||
      !Into(hit.acceleration, face)) {
    return false;
  }
  latched = true;
  origin = hit.center;
  outward = face;
  return true;
}

void ArenaContact::Observe(Vector center) {
  // E's seven samples spanned <0.3 units along the normal. Even before releasing W
  // the retreat exceeded 154. Keep 8 units of slack and ignore tangential motion.
  const float separation = Dot(Difference(center, origin), outward);
  if (latched && std::isfinite(separation) && separation > 8.0F) latched = false;
}

namespace {

// Steam E: read the same reflected properties as the probe, including both packed
// flags in HitResult. Failure of this group cannot disable the arena gate.
struct ContactTypes {
  ue::Declarations group{"arena contact"};
  ue::Bind actor{group, "Actor"};
  ue::Field<ue::Object> root{actor, "RootComponent"};
  ue::Bind pawn{group, "Pawn"};
  ue::Field<Vector> input{pawn, "LastControlInputVector"};
  ue::Field<ue::Object> controller{pawn, "Controller"};
  ue::Bind player_controller{group, "PlayerController"};
  ue::Bind character{group, "Character"};
  ue::Field<ue::Object> capsule{character, "CapsuleComponent"};
  ue::Field<ue::Object> movement{character, "CharacterMovement"};
  ue::Bind movement_component{group, "MovementComponent"};
  ue::Field<ue::Object> updated{movement_component, "UpdatedComponent"};
  ue::Bind character_movement{group, "CharacterMovementComponent"};
  ue::Field<Vector> acceleration{character_movement, "Acceleration"};
  ue::Bind scene{group, "SceneComponent"};
  ue::Field<ue::Object> parent{scene, "AttachParent"};
  ue::Field<Vector> center{scene, "RelativeLocation"};
  ue::Bind hit{group, "HitResult", ue::Bind::Kind::kStruct};
  ue::Field<bool> blocking{hit, "bBlockingHit"};
  ue::Field<bool> penetrating{hit, "bStartPenetrating"};
  ue::Field<float> time{hit, "Time"};
  ue::Field<VectorNetQuantizeNormal> normal{hit, "Normal"};
  ue::Field<VectorNetQuantizeNormal> impact_normal{hit, "ImpactNormal"};
  ue::Field<VectorNetQuantize> from{hit, "TraceStart"};
  ue::Field<VectorNetQuantize> to{hit, "TraceEnd"};
};

ContactTypes& Types() {
  static auto& types = *new ContactTypes;
  return types;
}

// Only this plain latch crosses a reload. Revalidate the hit's objects before reading
// the capsule again. A pending warning lives only in this load of the DLL.
struct Attempt {
  ArenaContact contact;
  ue::Object brush;
  ue::Object trigger;
  int32_t brush_slot = 0;
  ue::Object pawn;
  ue::Object capsule;
  int32_t pawn_slot = 0;
  int32_t capsule_slot = 0;
};

Attempt& SavedAttempt() {
  if (auto* saved = gml::mod::CurrentHost().State<Attempt>("cvap.arena-contact.v1")) return *saved;
  static Attempt local;
  return local;
}

memory::Address target = 0;
timing::Timing observer_time{std::chrono::microseconds(10)};
#ifdef CVAP_DEV
// Keep the watched brush sample separate from unrelated hits and the suite's idle calls.
timing::Timing brush_time{std::chrono::microseconds(10)};
#endif
// Game thread only. The detour never accesses host state or a queued job.
ue::Object watched;
ue::Object volume;
Attempt attempt;
bool pending = false;

bool PlayerCapsule(ue::Object pawn, ue::Object capsule) {
  const auto& t = Types();
  return pawn && capsule && t.character.Is(pawn) &&
         t.player_controller.Is(t.controller.Read(pawn)) && t.root.Read(pawn) == capsule &&
         t.capsule.Read(pawn) == capsule && !t.parent.Read(capsule);
}

void Record(ue::GameThread game_thread, ue::Object pawn, ue::Object capsule, ue::Struct hit) {
  game_thread.Check();
  if (!PlayerCapsule(pawn, capsule)) return;
  const auto& t = Types();
  const ue::Object move = t.movement.Read(pawn);
  if (!move || t.updated.Read(move) != capsule) return;
  const ArenaSweep sweep{.moved = true,
                         .blocking = t.blocking.Read(hit),
                         .penetrating = t.penetrating.Read(hit),
                         .time = t.time.Read(hit),
                         .normal = t.normal.Read(hit).value,
                         .impact_normal = t.impact_normal.Read(hit).value,
                         .from = t.from.Read(hit).value,
                         .to = t.to.Read(hit).value,
                         .input = t.input.Read(pawn),
                         .acceleration = t.acceleration.Read(move),
                         .center = t.center.Read(capsule)};
  ArenaContact contact;
  if (!contact.Deny(sweep)) return;

  attempt.contact = contact;
  attempt.brush = watched;
  attempt.trigger = volume;
  attempt.brush_slot = ue::ObjectIndex(watched);
  attempt.pawn = pawn;
  attempt.capsule = capsule;
  attempt.pawn_slot = ue::ObjectIndex(pawn);
  attempt.capsule_slot = ue::ObjectIndex(capsule);
  pending = true;
}

// Actor:ReceiveHit's Win64 wrapper (research/bosses.md, E). All three FVector
// arguments are indirect. The last argument is a reference to the original hit.
void ReceiveHit(void* actor, void* mine, void* other, void* component, uint8_t moved,
                const void* /*location*/, const void* /*normal*/, const void* /*impulse*/,
                const void* hit) {
  const timing::Scope timing(observer_time);
  if (moved != 1 || hit == nullptr) return;
  const auto thread = ue::GameThread::Current();
  if (!thread || !watched || watched.Address() != memory::AddressOf(component) ||
      volume.Address() != memory::AddressOf(other)) {
    return;
  }
#ifdef CVAP_DEV
  const timing::Scope brush_sample(brush_time);
#endif
  const ue::Object pawn(memory::AddressOf(actor));
  const ue::Object capsule(memory::AddressOf(mine));
  // A respawn may replace the character before the old pawn is destroyed.
  if (attempt.contact.latched && pawn == attempt.pawn && capsule == attempt.capsule) return;
  Record(*thread, pawn, capsule, ue::Struct(memory::AddressOf(hit)));
}

using ContactHook = entry::Hook<decltype(&ReceiveHit), &ReceiveHit>;

}  // namespace

#ifdef CVAP_DEV
Result<void> CallArenaObserverIdle(ue::GameThread game_thread, int calls) {
  game_thread.Check();
  if (target == 0) return {};  // no optional observer requested
  if (ContactHook::Target() == 0) return Fail("Actor:ReceiveHit isn't hooked");
  const auto before = observer_time.Peek().count;
  // A null component cannot match a watched brush. Only the observer sees this argument.
  const ArenaSweep unused;
  for (int i = 0; i < calls; ++i) {
    ReceiveHit(nullptr, nullptr, nullptr, nullptr, 1, nullptr, nullptr, nullptr, &unused);
  }
  if (std::cmp_less(observer_time.Peek().count - before, calls)) {
    return Fail("idle calls did not reach the ReceiveHit observer");
  }
  return {};
}
#endif

void SetReceiveHit(memory::Address address) { target = address; }

ue::Declarations& ArenaContactDeclarations() { return Types().group; }

Result<void> InstallArenaContactHook(const gml::mod::Host& host) {
  if (target == 0 || !Types().group.Ready()) return {};
  timing::Register("hook Actor:ReceiveHit", &observer_time);
#ifdef CVAP_DEV
  timing::Register("arena brush hits", &brush_time);
#endif
  return ContactHook::Install(host, target);
}

void ForgetArenaContactHook() {
  ContactHook::Forget();
  target = 0;
}

void DropArenaDenial(ue::GameThread game_thread) {
  game_thread.Check();
  pending = false;
}

void WatchArenaBrush(ue::GameThread game_thread, ue::Object brush) {
  game_thread.Check();
  pending = false;
  watched = {};
  if (!brush || ContactHook::Target() == 0) return;
  volume = ue::Outer(brush);
  const auto& prior = SavedAttempt();
  const bool same =
      prior.brush == brush && prior.trigger == volume && prior.brush_slot == ue::ObjectIndex(brush);
  attempt = same ? prior : Attempt{};
  watched = brush;
  OnArenaContactTick(game_thread);
}

void OnArenaContactTick(ue::GameThread game_thread) {
  if (!watched || !attempt.contact.latched) return;
  const auto pawn = ue::StillAt(game_thread, attempt.pawn_slot, attempt.pawn);
  const auto capsule = ue::StillAt(game_thread, attempt.capsule_slot, attempt.capsule);
  if (!pawn || !capsule) {
    attempt = {};
  } else if (!PlayerCapsule(pawn, capsule)) {
    // Losing possession transiently is not evidence of separation.
    pending = false;
    return;
  } else {
    attempt.contact.Observe(Types().center.Read(capsule));
  }
  if (!attempt.contact.latched) pending = false;
  if (pending || !attempt.contact.latched) SavedAttempt() = attempt;
}

bool ArenaDenialPending() { return pending; }

Result<bool> ConsumeArenaContact(ue::GameThread game_thread, ue::Object brush) {
  if (!std::exchange(pending, false) || !brush || brush != watched || !attempt.contact.latched) {
    return false;
  }
  const auto capsule = ue::StillAt(game_thread, attempt.capsule_slot, attempt.capsule);
  if (!capsule) return false;
  const auto player = Player::Find(game_thread);
  if (!player) return std::unexpected(player.error());
  return player->Character() == attempt.pawn && PlayerCapsule(attempt.pawn, capsule);
}

}  // namespace cvap::cv
