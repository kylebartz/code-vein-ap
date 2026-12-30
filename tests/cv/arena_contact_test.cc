// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/arena_contact.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "doctest/doctest.h"

#include "base/memory.h"
#include "cv/arena_gate.h"
#include "cv/cv.h"
#include "cv/fake_game_thread.h"
#include "support/fake_host.h"
#include "support/fake_memory.h"
#include "ue/fake_engine.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {
namespace {

// Steam E frame 346, then the sustained sweeps at frame 370 (research/bosses.md).
constexpr ArenaSweep kPush{.moved = true,
                           .blocking = true,
                           .time = 0.8888203F,
                           .normal = {.x = -1, .y = 0, .z = 0},
                           .impact_normal = {.x = -1, .y = 0, .z = 0},
                           .from = {.x = -17042.125F, .y = -10341, .z = 40898},
                           .to = {.x = -17039.979F, .y = -10341, .z = 40898},
                           .input = {.x = 1, .y = 0, .z = 0},
                           .acceleration = {.x = 2048, .y = 0, .z = 0},
                           .center = {.x = -17040.102F, .y = -10341, .z = 40898.918F}};

TEST_CASE("the west push, release, slide and re-press stay one attempt until retreat") {
  ArenaContact contact;
  REQUIRE(contact.Deny(kPush));
  ArenaSweep pressure = kPush;
  pressure.time = 0;
  pressure.from.x = -17040.1F;
  pressure.to.x = -17039.53F;
  for (int i = 0; i < 294; ++i) CHECK_FALSE(contact.Deny(pressure));
  contact.Observe({.x = -17040.377F, .y = -10341, .z = 40898.86F});
  CHECK_FALSE(contact.Deny(pressure));
  contact.Observe({.x = -17040.1F, .y = -10000, .z = 40898});
  CHECK_FALSE(contact.Deny(pressure));
  // The latch alone survives a reload. E frame 925 already separated before release.
  auto restored = contact;
  CHECK_FALSE(restored.Deny(pressure));
  restored.Observe({.x = -17194.44F, .y = -10341, .z = 40860.54F});
  CHECK(restored.Deny(kPush));
  CHECK_FALSE(restored.Deny(pressure));
}

TEST_CASE("contact needs a moving blocking sweep and player intent into the same face") {
  ArenaSweep hit = kPush;
  SUBCASE("other side of the hit") { hit.moved = false; }
  SUBCASE("invalid sweep time") { hit.time = 1.1F; }
  SUBCASE("overlap") { hit.blocking = false; }
  SUBCASE("depenetration") { hit.penetrating = true; }
  SUBCASE("no input") { hit.input = {}; }
  SUBCASE("no acceleration") { hit.acceleration = {}; }
  SUBCASE("outward") { hit.input.x = -1; }
  SUBCASE("tangent") { hit.input = {.x = 0, .y = 1, .z = 0}; }
  SUBCASE("roundoff along the face") { hit.input = {.x = 0.000001F, .y = 1, .z = 0}; }
  SUBCASE("stationary") { hit.to = hit.from; }
  SUBCASE("wrong normal") { hit.normal.x = 1; }
  SUBCASE("floor") { hit.normal = hit.impact_normal = {.x = 0, .y = 0, .z = 1}; }
  ArenaContact contact;
  CHECK_FALSE(contact.Deny(hit));
  CHECK(contact.Deny(kPush));
}

TEST_CASE("separation follows the first contact plane in any direction") {
  ArenaSweep hit = kPush;
  hit.normal = hit.impact_normal = {.x = 0, .y = 1, .z = 0};
  hit.input = hit.acceleration = {.x = 0, .y = -1, .z = 0};
  hit.from = {.x = 0, .y = 1, .z = 0};
  hit.to = hit.center = {};
  ArenaContact contact;
  REQUIRE(contact.Deny(hit));
  contact.Observe({.x = 500, .y = 1, .z = 0});
  CHECK_FALSE(contact.Deny(hit));
  contact.Observe({.x = 0, .y = -100, .z = 0});
  CHECK_FALSE(contact.Deny(hit));
  contact.Observe({.x = 0, .y = 100, .z = 0});
  CHECK(contact.Deny(hit));
}

// The caller at Steam RVA 0xDF6B455 passes four object pointers, one byte and
// four indirect arguments (research/bosses.md, E). Give every pointer a unique value.
std::array<const void*, 8> forwarded;
uint8_t forwarded_moved = 0;
int original_calls = 0;
void OriginalHit(void* pawn, void* mine, void* other, void* brush, uint8_t moved,
                 const void* location, const void* normal, const void* impulse, const void* hit) {
  ++original_calls;
  forwarded = {pawn, mine, other, brush, location, normal, impulse, hit};
  forwarded_moved = moved;
}

// A compact reflected layout for the observer only. No arena, reward or player
// bindings are needed to forward the engine's event.
struct ContactEngine {
  test::FakeMemory memory;
  test::FakeEngine fake{memory};
  memory::Address vector = fake.MakeStruct("Vector", 12);
  // Steam FHitResult fields have distinct reflected names despite sharing FVector's size.
  memory::Address normal = fake.MakeStruct("Vector_NetQuantizeNormal", 12);
  memory::Address trace = fake.MakeStruct("Vector_NetQuantize", 12);

  void VectorField(memory::Address owner, std::string_view name, int32_t offset,
                   memory::Address type) {
    const auto field =
        fake.AddProperty(owner, name, fake.PropertyClass("StructProperty"), offset, 12);
    memory.Write(field + test::FakeEngine::kPropertyInner, type);
  }
  void Flag(memory::Address owner, std::string_view name, uint8_t mask) {
    const auto field = fake.AddProperty(owner, name, fake.PropertyClass("BoolProperty"), 0, 1);
    memory.Write(field + test::FakeEngine::kBoolFieldMask, mask);
  }
  ContactEngine() {
    const auto object = fake.ObjectClass();
    const auto pointer = fake.PropertyClass("ObjectProperty");
    const auto actor = fake.MakeClass("Actor", object, 0x40);
    const auto pawn = fake.MakeClass("Pawn", actor, 0x60);
    const auto character = fake.MakeClass("Character", pawn, 0x80);
    fake.MakeClass("PlayerController", actor, 0x50);
    const auto movement = fake.MakeClass("MovementComponent", object, 0x40);
    const auto walking = fake.MakeClass("CharacterMovementComponent", movement, 0x60);
    const auto scene = fake.MakeClass("SceneComponent", object, 0x50);
    fake.AddProperty(actor, "RootComponent", pointer, 0x28, 8);
    fake.AddProperty(pawn, "Controller", pointer, 0x40, 8);
    VectorField(pawn, "LastControlInputVector", 0x48, vector);
    fake.AddProperty(character, "CapsuleComponent", pointer, 0x60, 8);
    fake.AddProperty(character, "CharacterMovement", pointer, 0x68, 8);
    fake.AddProperty(movement, "UpdatedComponent", pointer, 0x28, 8);
    VectorField(walking, "Acceleration", 0x40, vector);
    fake.AddProperty(scene, "AttachParent", pointer, 0x28, 8);
    VectorField(scene, "RelativeLocation", 0x30, vector);
    const auto hit = fake.MakeStruct("HitResult", 136);
    Flag(hit, "bBlockingHit", 1);
    Flag(hit, "bStartPenetrating", 2);
    fake.AddProperty(hit, "Time", fake.PropertyClass("FloatProperty"), 4, 4);
    VectorField(hit, "Normal", 36, normal);
    VectorField(hit, "ImpactNormal", 48, normal);
    VectorField(hit, "TraceStart", 60, trace);
    VectorField(hit, "TraceEnd", 72, trace);
    ue::SetGlobals(fake.Globals());
    test::UseFakeHost();
  }
  ContactEngine(const ContactEngine&) = delete;
  ContactEngine& operator=(const ContactEngine&) = delete;
  ContactEngine(ContactEngine&&) = delete;
  ContactEngine& operator=(ContactEngine&&) = delete;
  ~ContactEngine() { Stop(); }
};

TEST_CASE("the optional ReceiveHit observer leaves all nine arguments and native dispatch intact") {
  const ContactEngine engine;
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- a function as the game has it
  const auto target = reinterpret_cast<memory::Address>(&OriginalHit);
  SetReceiveHit(target);
  SUBCASE("a refused hook does not fail initialization") {
    test::OnGameThread([](ue::GameThread token) { REQUIRE(OnFirstTick(token)); });
    CHECK(test::Hooks().empty());
    test::OnGameThread(
        [](ue::GameThread token) { CHECK_FALSE(CallArenaObserverIdle(token, 1000)); });
    CHECK_FALSE(ArenaDenialPending());
  }
  SUBCASE("no held brush") {
    test::AcceptHooks();
    test::OnGameThread([](ue::GameThread token) { REQUIRE(OnFirstTick(token)); });
    REQUIRE_EQ(test::Hooks().size(), 1U);
    original_calls = 0;
    test::OnGameThread([](ue::GameThread token) { REQUIRE(CallArenaObserverIdle(token, 1000)); });
    CHECK_EQ(original_calls, 0);
    CHECK_FALSE(ArenaDenialPending());
    const auto& hook = test::Hooks().front();
    REQUIRE_EQ(memory::AddressOf(hook.target), target);
    const auto detour = memory::Function<decltype(&OriginalHit)>(memory::AddressOf(hook.detour));
    std::array<int, 8> data{};
    original_calls = 0;
    detour(data.data(), &data[1], &data[2], &data[3], 1, &data[4], &data[5], &data[6], &data[7]);
    CHECK_EQ(original_calls, 1);
    CHECK_EQ(forwarded_moved, 1);
    for (std::size_t i = 0; i < data.size(); ++i) CHECK_EQ(forwarded.at(i), &data.at(i));
    CHECK_FALSE(ArenaDenialPending());
  }
}
}  // namespace
}  // namespace cvap::cv
