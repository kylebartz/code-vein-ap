// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/ue.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "doctest/doctest.h"

#include "base/error.h"
#include "base/memory.h"
#include "support/fake_memory.h"
#include "ue/fake_engine.h"
#include "ue/game_thread.h"
#include "ue/task_queue.h"

namespace cvap {

namespace {

using memory::Address;
using test::FakeEngine;

// Runs fn with a GameThread token: on this thread, as the queue's own.
void OnGameThread(const std::function<void(ue::GameThread)>& fn) {
  ue::TaskQueue queue;
  queue.RunQueued();
  REQUIRE(queue.Run(fn, std::chrono::seconds(1)));
}

// A fake engine set as the engine layer's globals for one test.
struct Engine {
  test::FakeMemory memory;
  FakeEngine fake{memory};
  Engine() { ue::SetGlobals(fake.Globals()); }
};

// The engine's classes: Engine <- GameEngine <- AppGameEngine, in /Script/Engine.
struct Classes : Engine {
  Address engine_package = fake.AddObject("/Script/Engine", fake.PackageClass());
  Address engine = fake.MakeClass("Engine", fake.ObjectClass(), 0x40, engine_package);
  Address game_engine = fake.MakeClass("GameEngine", engine, 0x50, engine_package);
  Address app_game_engine = fake.MakeClass("AppGameEngine", game_engine, 0x60, engine_package);
};

}  // namespace

TEST_CASE("names come from the pool, with the number as a suffix") {
  Engine e;
  const int game_engine = e.fake.Name("GameEngine");
  const int wide = e.fake.WideName(u"Grüße€");

  CHECK(ue::Started());
  CHECK(ue::Name(0) == "None");
  CHECK(ue::Name(game_engine) == "GameEngine");
  CHECK(ue::Name(game_engine, 1) == "GameEngine_0");  // Number 1 is _0, as the engine prints
  CHECK(ue::Name(game_engine, 3) == "GameEngine_2");
  CHECK(ue::Name(wide) ==
        "Gr\xC3\xBC\xC3\x9F"
        "e\xE2\x82\xAC");  // UTF-8 by hand
  CHECK(ue::Name(100000).empty());
  CHECK(ue::Name(-1).empty());
}

TEST_CASE("an empty name pool or object array means the engine hasn't started") {
  test::FakeMemory memory;
  ue::SetGlobals({.gnames = memory.Allocate(8), .guobjectarray = 0, .process_event_slot = 0});
  CHECK_FALSE(ue::Started());
  CHECK(ue::Name(0).empty());
}

TEST_CASE("an object's name, class and path as the engine prints them") {
  Classes c;
  FakeEngine& f = c.fake;
  // research/engine.md: /Game/Maps/MainGame.MainGame:PersistentLevel.BP_Player_C_0, where the
  // level is a subobject of the world, a top-level object of the map package.
  const Address map = f.AddObject("/Game/Maps/MainGame", f.PackageClass());
  const Address world = f.AddObject("MainGame", f.MakeClass("World", f.ObjectClass()), map);
  const Address level =
      f.AddObject("PersistentLevel", f.MakeClass("Level", f.ObjectClass()), world);
  const Address player_class = f.MakeClass("BP_Player_C", f.ObjectClass());
  const Address player = f.AddObject("BP_Player_C", player_class, level);
  f.Memory().Write<int32_t>(player + FakeEngine::kObjectName + 4, 1);  // Number 1: _0

  CHECK(ue::Path(ue::Object(player)) ==
        "/Game/Maps/MainGame.MainGame:PersistentLevel.BP_Player_C_0");
  CHECK(ue::Path(ue::Object(c.game_engine)) == "/Script/Engine.GameEngine");
  CHECK(ue::ObjectName(ue::Object(player)) == "BP_Player_C_0");
  CHECK(ue::ClassName(ue::Object(player)) == "BP_Player_C");

  CHECK(ue::ObjectName(ue::Object()) == "None");
  CHECK(ue::Path(ue::Object()) == "None");
}

TEST_CASE("classes, their supers, and what an object is") {
  Classes c;
  FakeEngine& f = c.fake;
  const Address engine = f.AddObject("AppGameEngine", c.app_game_engine);
  const Address default_engine = f.AddObject("Default__AppGameEngine", c.app_game_engine,
                                             c.engine_package, FakeEngine::kRfClassDefaultObject);

  OnGameThread([&](ue::GameThread game_thread) {
    const ue::Class game_engine = ue::FindClass(game_thread, "GameEngine");
    CHECK(game_engine.Address() == c.game_engine);
    CHECK_FALSE(ue::FindClass(game_thread, "NoSuchClass"));
    CHECK_FALSE(ue::FindClass(game_thread, "AppGameEngine_C"));

    CHECK(ue::IsClass(game_engine));
    CHECK_FALSE(ue::IsClass(ue::Object(engine)));
    CHECK(ue::AsClass(ue::Object(engine)) == ue::Class());
    CHECK(ue::SuperClass(ue::Class(c.app_game_engine)) == game_engine);
    CHECK(ue::IsA(ue::Object(engine), game_engine));
    CHECK_FALSE(ue::IsA(ue::Object(c.engine_package), game_engine));

    CHECK(ue::FindInstance(game_thread, game_engine).Address() == engine);
    CHECK(ue::DefaultObject(game_thread, ue::Class(c.app_game_engine)).Address() == default_engine);
    CHECK(ue::IsDefaultObject(ue::Object(default_engine)));

    CHECK(ue::StructSize(game_engine) == 0x50);
    CHECK(ue::StructAlignment(game_engine) == 8);
  });
}

TEST_CASE("the load guard leaves out objects being loaded or destroyed") {
  Classes c;
  FakeEngine& f = c.fake;
  const Address loading =
      f.AddObject("Loading", c.game_engine, 0, FakeEngine::kRfNeedLoad);  // object flags
  const Address dying =
      f.AddObject("Dying", c.game_engine, 0, 0, FakeEngine::kIfPendingKill);  // the item's flags
  const Address live = f.AddObject("Live", c.game_engine);

  OnGameThread([&](ue::GameThread game_thread) {
    std::vector<Address> seen;
    const int skipped = ue::ForEachObject(game_thread, [&](ue::Object object) {
      seen.push_back(object.Address());
      return true;
    });

    CHECK(skipped == 2);
    CHECK(std::ranges::find(seen, loading) == seen.end());
    CHECK(std::ranges::find(seen, dying) == seen.end());
    CHECK(seen.back() == live);
    CHECK(ue::FindInstance(game_thread, ue::Class(c.game_engine)).Address() == live);
  });
}

TEST_CASE("iteration stops when the callback says so") {
  const Classes c;
  OnGameThread([&](ue::GameThread game_thread) {
    int calls = 0;
    ue::ForEachObject(game_thread, [&](ue::Object) { return ++calls < 3; });
    CHECK(calls == 3);
  });
}

TEST_CASE("properties, with a bitfield bool's byte and bit") {
  Classes c;
  FakeEngine& f = c.fake;
  const Address int_property = f.MakeClass("IntProperty", f.ObjectClass());
  const Address bool_property = f.MakeClass("BoolProperty", f.ObjectClass());
  const Address actor = f.MakeClass("Actor", f.ObjectClass(), 0x328);
  f.AddProperty(actor, "Health", int_property, 0x30, 4, 0x5);
  // research/engine.md: Actor.bNetLoadOnClient at 0x8C + ByteOffset 1, bit 0x02.
  const Address flag = f.AddProperty(actor, "bNetLoadOnClient", bool_property, 0x8C, 1);
  f.Memory().Write<uint8_t>(flag + FakeEngine::kBoolByteOffset, 1);
  f.Memory().Write<uint8_t>(flag + FakeEngine::kBoolFieldMask, 0x02);
  const Address pawn = f.MakeClass("Pawn", actor, 0x400);

  const std::vector<ue::PropertyInfo> properties = ue::Properties(ue::Struct(actor));
  REQUIRE(properties.size() == 2);
  CHECK(properties[0].name == "Health");
  CHECK(properties[0].type == "IntProperty");
  CHECK(properties[0].offset == 0x30);
  CHECK(properties[0].size == 4);
  CHECK(properties[0].flags == 0x5);
  CHECK(properties[1].name == "bNetLoadOnClient");
  CHECK(properties[1].offset == 0x8D);
  CHECK(properties[1].bit_mask == 0x02);

  CHECK(ue::Properties(ue::Struct(pawn)).empty());                // own fields only
  CHECK(ue::PropertyOffset(ue::Struct(pawn), "Health") == 0x30);  // inherited
  CHECK(ue::PropertyOffset(ue::Struct(pawn), "Mana") == -1);
}

TEST_CASE("an enum's names and values") {
  Engine e;
  FakeEngine& f = e.fake;
  // research/engine.md: EAppNetworkMode, Online 0, Offline 1.
  const Address enumeration = f.AddObject("EAppNetworkMode", f.MakeClass("Enum", f.ObjectClass()));
  const Address pairs = f.Memory().Allocate(32);
  f.Memory().Write<int32_t>(pairs, f.Name("EAppNetworkMode::Online"));
  f.Memory().Write<int64_t>(pairs + 8, 0);
  f.Memory().Write<int32_t>(pairs + 16, f.Name("EAppNetworkMode::Offline"));
  f.Memory().Write<int64_t>(pairs + 24, 1);
  f.Memory().Write(enumeration + FakeEngine::kEnumNames, pairs);
  f.Memory().Write<int32_t>(enumeration + FakeEngine::kEnumNames + 8, 2);

  CHECK(ue::AsEnum(ue::Object(enumeration)));
  const std::vector<ue::EnumValue> values = ue::EnumValues(ue::Enum(enumeration));
  REQUIRE(values.size() == 2);
  CHECK(values[0].name == "EAppNetworkMode::Online");
  CHECK(values[0].value == 0);
  CHECK(values[1].name == "EAppNetworkMode::Offline");
  CHECK(values[1].value == 1);
}

namespace {

// CharacterHelper:IsDying(target: Object) -> bool, as research/engine.md has it on Steam: flags
// 0x14022401 (native, static), 9 bytes of parameters, the return at 8, Func a jmp stub.
struct IsDying : Classes {
  Address object_property = fake.MakeClass("ObjectProperty", fake.ObjectClass());
  Address bool_property = fake.MakeClass("BoolProperty", fake.ObjectClass());
  Address helper = fake.MakeClass("CharacterHelper", fake.ObjectClass());
  Address stub = fake.Memory().Allocate(16);
  Address function = fake.AddFunction(helper, "IsDying", 0x14022401, 9, 8, stub);
  Address target = fake.AddProperty(function, "target", object_property, 0, 8, 0x80);
  Address return_value = fake.AddProperty(function, "ReturnValue", bool_property, 8, 1, 0x480);

  IsDying() {
    // jmp rel32 to stub + 5 + 0x1000.
    fake.Memory().Write<uint8_t>(stub, 0xE9);
    fake.Memory().Write<int32_t>(stub + 1, 0x1000);
    fake.Memory().Write<uint8_t>(return_value + FakeEngine::kBoolFieldMask, 0xFF);
  }
};

}  // namespace

TEST_CASE("a function by Class:Function, and what reflection says of it") {
  IsDying d;
  const Address subclass = d.fake.MakeClass("PlayerCharacterHelper", d.helper);
  OnGameThread([&](ue::GameThread game_thread) {
    const ue::Function function = ue::FindFunction(game_thread, "CharacterHelper:IsDying");
    CHECK(function.Address() == d.function);
    CHECK(ue::FindFunction(game_thread, "PlayerCharacterHelper:IsDying") == function);
    CHECK_FALSE(ue::FindFunction(game_thread, "CharacterHelper:IsAlive"));
    CHECK_FALSE(ue::FindFunction(game_thread, "IsDying"));

    const ue::FunctionInfo info = ue::ReadFunctionInfo(function);
    CHECK(info.flags == 0x14022401);
    CHECK(info.parms_size == 9);
    CHECK(info.return_offset == 8);
    CHECK(info.func == d.stub);
    CHECK(info.native == d.stub + 5 + 0x1000);

    REQUIRE(ue::Functions(ue::Struct(d.helper)).size() == 1);
    CHECK(ue::Functions(ue::Struct(subclass)).empty());
  });
}

TEST_CASE("a function's parameters are set by name, and checked") {
  const IsDying d;
  ue::Params params{ue::Function(d.function)};
  CHECK(params.Bytes().size() == 9);

  const ue::Object pawn(0x7FF6'1234'5678);
  REQUIRE(params.Set("target", pawn));
  uint64_t written = 0;
  std::memcpy(&written, params.Bytes().data(), 8);
  CHECK(written == 0x7FF6'1234'5678);

  const Result<void> unknown = params.Set("victim", pawn);
  REQUIRE_FALSE(unknown);
  CHECK(unknown.error().message == "IsDying has no parameter victim");

  const Result<void> too_big = params.Set("ReturnValue", uint64_t{1});
  REQUIRE_FALSE(too_big);
  CHECK(too_big.error().message == "IsDying's parameter ReturnValue is 1 bytes, not 8");

  params.Bytes()[8] = std::byte{1};
  CHECK(params.ReturnValue<bool>() == Result<bool>(true));
}

TEST_CASE("only parameters are set, and only with a value that fits") {
  Classes c;
  FakeEngine& f = c.fake;
  // KismetMathLibrary:Add_IntInt(A, B) -> int: three 4-byte parameters (CPF_Parm 0x80, the
  // return also CPF_ReturnParm 0x400), and a local that isn't one (no CPF_Parm).
  const Address int_property = f.MakeClass("IntProperty", f.ObjectClass());
  const Address library = f.MakeClass("KismetMathLibrary", f.ObjectClass());
  const Address add = f.AddFunction(library, "Add_IntInt", 0x14022401, 16, 8, 0);
  f.AddProperty(add, "A", int_property, 0, 4, 0x80);
  f.AddProperty(add, "B", int_property, 4, 4, 0x80);
  f.AddProperty(add, "ReturnValue", int_property, 8, 4, 0x480);
  f.AddProperty(add, "Temp", int_property, 12, 4, 0);

  ue::Params params{ue::Function(add)};
  REQUIRE(params.Set("A", int32_t{2}));
  REQUIRE(params.Set("B", int32_t{3}));

  const Result<void> local = params.Set("Temp", int32_t{1});
  REQUIRE_FALSE(local);
  CHECK(local.error().message == "Add_IntInt has no parameter Temp");

  const Result<void> wide = params.Set("A", int64_t{2});  // fits the block, not the parameter
  REQUIRE_FALSE(wide);
  CHECK(wide.error().message == "Add_IntInt's parameter A is 4 bytes, not 8");

  int32_t b = 0;
  std::memcpy(&b, params.Bytes().subspan(4).data(), 4);
  CHECK(b == 3);
}

namespace {

// The game's ProcessEvent, as the test sees it: what it was called with.
struct Called {
  Address object = 0, function = 0;
  void* params = nullptr;
};
Called called;
void ProcessEvent(Address object, Address function, void* params) {
  called = {.object = object, .function = function, .params = params};
  std::span(static_cast<std::byte*>(params), 9)[8] = std::byte{1};  // IsDying returns true
}

}  // namespace

TEST_CASE("a call goes through the object's ProcessEvent vtable slot") {
  IsDying d;
  // research/engine.md: calls go through vtable slot 0x3F.
  const Address vtable = d.fake.Memory().Allocate(std::size_t{0x40} * 8);
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- a function as the game has it
  const auto process_event_address = reinterpret_cast<Address>(&ProcessEvent);
  d.fake.Memory().Write(vtable + (Address{0x3F} * 8), process_event_address);
  const Address helper_default = d.fake.AddObject("Default__CharacterHelper", d.helper);
  d.fake.Memory().Write(helper_default, vtable);
  ue::Params params{ue::Function(d.function)};

  OnGameThread([&](ue::GameThread game_thread) {
    ue::Call(game_thread, ue::Object(helper_default), params);
  });

  CHECK(called.object == helper_default);
  CHECK(called.function == d.function);
  CHECK(called.params == params.Bytes().data());
  CHECK(params.ReturnValue<bool>() == Result<bool>(true));
}

TEST_CASE("jmp stubs are followed, at most three") {
  test::FakeMemory memory;
  const Address code = memory.Allocate(32);
  for (Address at = code; at < code + 20; at += 5) {  // four jmps, each to the next
    memory.Write<uint8_t>(at, 0xE9);
    memory.Write<int32_t>(at + 1, 0);
  }

  CHECK(ue::FollowJmps(code + 15) == code + 20);
  CHECK(ue::FollowJmps(code) == code + 15);  // the fourth is left alone
  CHECK(ue::FollowJmps(code + 20) == code + 20);
}

}  // namespace cvap
