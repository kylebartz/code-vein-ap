// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/ue.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "doctest/doctest.h"

#include "base/error.h"
#include "base/memory.h"
#include "support/fake_memory.h"
#include "ue/containers.h"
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

// The encodings are the Unicode Standard's (chapter 3, "UTF-8" and "UTF-16"): U+00E9 is C3 A9,
// U+20AC is E2 82 AC, and U+1F600 is F0 9F 98 80 in UTF-8 and D83D DE00 in UTF-16. C0 starts only
// an overlong form, and AF and FF start no sequence. Table 3-7 rules out E0 80 AF (an overlong
// U+002F) and ED A0 80 (the surrogate U+D800).
TEST_CASE("UTF-8 names become UTF-16, and a byte that starts no sequence becomes U+FFFD") {
  CHECK(ue::ToUtf16("Alice") == u"Alice");
  CHECK(ue::ToUtf16("Caf\xC3\xA9 \xE2\x82\xAC") == u"Caf\u00E9 \u20AC");
  CHECK(ue::ToUtf16("\xF0\x9F\x98\x80") == u"\xD83D\xDE00");
  CHECK(ue::ToUtf16("a\xFF"
                    "b\xC0\xAF") == u"a\uFFFDb\uFFFD\uFFFD");
  CHECK(ue::ToUtf16("cut \xE2\x82") == u"cut \uFFFD\uFFFD");
  CHECK(ue::ToUtf16("\xE0\x80\xAF") == u"\uFFFD\uFFFD\uFFFD");
  CHECK(ue::ToUtf16("\xED\xA0\x80") == u"\uFFFD\uFFFD\uFFFD");
}

TEST_CASE("names come from the pool, with the number as a suffix") {
  Engine e;
  const int game_engine = e.fake.Name("GameEngine");
  const int wide = e.fake.WideName(u"Grüße€");

  CHECK(ue::Started());
  CHECK_EQ(ue::Name(0), "None");
  CHECK_EQ(ue::Name(game_engine), "GameEngine");
  CHECK_EQ(ue::Name(game_engine, 1), "GameEngine_0");  // Number 1 is _0, as the engine prints
  CHECK_EQ(ue::Name(game_engine, 3), "GameEngine_2");
  CHECK_EQ(ue::Name(wide),
           "Gr\xC3\xBC\xC3\x9F"
           "e\xE2\x82\xAC");  // UTF-8 by hand
  CHECK(ue::Name(100000).empty());
  CHECK(ue::Name(-1).empty());
}

TEST_CASE("a name is compared in place as Name prints it, suffix included") {
  Engine e;
  const int item = e.fake.Name("FieldTrigger_Item_C11");
  const int wide = e.fake.WideName(u"Grüße€");
  const int wide_ascii = e.fake.WideName(u"Add4");
  using ue::FName;

  CHECK_EQ(ue::NameIs(FName{.index = item, .number = 0}, "FieldTrigger_Item_C11"), true);
  // Number 13 prints as _12, as the engine names FieldTrigger_Item_C11_12.
  CHECK_EQ(ue::NameIs(FName{.index = item, .number = 13}, "FieldTrigger_Item_C11_12"), true);
  CHECK_EQ(ue::NameIs(FName{.index = item, .number = 13}, "FieldTrigger_Item_C11_2"), false);
  CHECK_EQ(ue::NameIs(FName{.index = item, .number = 13}, "FieldTrigger_Item_C1112"), false);
  CHECK_EQ(ue::NameIs(FName{.index = item, .number = 0}, "FieldTrigger_Item_C11_12"), false);
  CHECK_EQ(ue::NameIs(FName{.index = item, .number = 0}, "FieldTrigger_Item_C1"), false);
  CHECK_EQ(ue::NameIs(FName{.index = item, .number = 0}, "FieldTrigger_Item_C111"), false);
  CHECK_EQ(ue::NameIs(FName{.index = item, .number = 0}, "fieldTrigger_Item_C11"), false);
  CHECK_EQ(ue::NameIs(FName{.index = wide_ascii, .number = 0}, "Add4"), true);
  CHECK_EQ(ue::NameIs(FName{.index = wide_ascii, .number = 0}, "Add"), false);
  CHECK_EQ(ue::NameIs(FName{.index = wide, .number = 0}, ue::Name(wide)), true);
  CHECK_EQ(ue::NameIs(FName{.index = wide, .number = 0}, "Gr"), false);

  // A name the pool doesn't have can't be compared.
  CHECK_FALSE(ue::NameIs(FName{.index = 100000, .number = 0}, "None").has_value());
  CHECK_FALSE(ue::NameIs(FName{.index = -1, .number = 0}, "None").has_value());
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

  CHECK_EQ(ue::Path(ue::Object(player)),
           "/Game/Maps/MainGame.MainGame:PersistentLevel.BP_Player_C_0");
  CHECK_EQ(ue::Path(ue::Object(c.game_engine)), "/Script/Engine.GameEngine");
  CHECK_EQ(ue::ObjectName(ue::Object(player)), "BP_Player_C_0");
  CHECK_EQ(ue::ClassName(ue::Object(player)), "BP_Player_C");

  CHECK_EQ(ue::ObjectName(ue::Object()), "None");
  CHECK_EQ(ue::Path(ue::Object()), "None");
}

// A default object the engine is still loading is left out, as a walk of the array leaves it out.
TEST_CASE("a class's default object, behind the load guard") {
  Classes c;
  FakeEngine& f = c.fake;
  const Address loading = f.AddObject("Default__AppGameEngine", c.app_game_engine, c.engine_package,
                                      FakeEngine::kRfClassDefaultObject | FakeEngine::kRfNeedLoad);

  OnGameThread([&](ue::GameThread game_thread) {
    CHECK_FALSE(ue::DefaultObject(game_thread, ue::Class(c.app_game_engine)));
    f.Memory().Write<int32_t>(loading + FakeEngine::kObjectFlags,
                              FakeEngine::kRfClassDefaultObject);
    CHECK_EQ(ue::DefaultObject(game_thread, ue::Class(c.app_game_engine)).Address(), loading);
  });
}

TEST_CASE("classes, their supers, and what an object is") {
  Classes c;
  FakeEngine& f = c.fake;
  const Address engine = f.AddObject("AppGameEngine", c.app_game_engine);
  const Address default_engine = f.AddObject("Default__AppGameEngine", c.app_game_engine,
                                             c.engine_package, FakeEngine::kRfClassDefaultObject);

  OnGameThread([&](ue::GameThread game_thread) {
    const uint64_t walks = ue::ObjectWalks();
    const ue::Class game_engine = ue::FindClass(game_thread, "GameEngine");
    CHECK_EQ(game_engine.Address(), c.game_engine);
    CHECK_EQ(ue::ObjectWalks(), walks + 1);  // each lookup by name is a walk of the array
    CHECK(ue::IsA(ue::Object(engine), game_engine));
    CHECK_EQ(ue::ObjectWalks(), walks + 1);  // reading an object's class isn't
    CHECK_FALSE(ue::FindClass(game_thread, "NoSuchClass"));
    CHECK_FALSE(ue::FindClass(game_thread, "AppGameEngine_C"));

    CHECK(ue::IsClass(game_engine));
    CHECK_FALSE(ue::IsClass(ue::Object(engine)));
    CHECK_EQ(ue::AsClass(ue::Object(engine)), ue::Class());
    CHECK_EQ(ue::SuperClass(ue::Class(c.app_game_engine)), game_engine);
    CHECK(ue::IsA(ue::Object(engine), game_engine));
    CHECK_FALSE(ue::IsA(ue::Object(c.engine_package), game_engine));

    CHECK_EQ(ue::FindInstance(game_thread, game_engine).Address(), engine);
    const uint64_t before_default = ue::ObjectWalks();
    CHECK_EQ(ue::DefaultObject(game_thread, ue::Class(c.app_game_engine)).Address(),
             default_engine);
    CHECK_EQ(ue::ObjectWalks(), before_default);  // read from the class, not found by a walk
    CHECK(ue::IsDefaultObject(ue::Object(default_engine)));
    CHECK_FALSE(ue::DefaultObject(game_thread, game_engine));  // it has none

    CHECK_EQ(ue::StructSize(game_engine), 0x50);
    CHECK_EQ(ue::StructAlignment(game_engine), 8);
  });
}

TEST_CASE("an object seen earlier is still there only while its slot holds it, live") {
  Classes c;
  FakeEngine& f = c.fake;
  const Address live = f.AddObject("Live", c.game_engine);
  const Address dying =
      f.AddObject("Dying", c.game_engine, 0, 0, FakeEngine::kIfPendingKill);  // the item's flags
  const int live_index = ue::ObjectIndex(ue::Object(live));
  const int dying_index = ue::ObjectIndex(ue::Object(dying));
  CHECK_EQ(dying_index, live_index + 1);  // research/engine.md: InternalIndex is the slot

  OnGameThread([&](ue::GameThread game_thread) {
    CHECK_EQ(ue::StillAt(game_thread, live_index, ue::Object(live)).Address(), live);
    // Another object in the slot: the one seen earlier is gone (and isn't read).
    CHECK_FALSE(ue::StillAt(game_thread, dying_index, ue::Object(0x1234)));
    CHECK_FALSE(ue::StillAt(game_thread, dying_index, ue::Object(dying)));  // being destroyed
    CHECK_FALSE(ue::StillAt(game_thread, 100000, ue::Object(live)));        // past the array
    CHECK_FALSE(ue::StillAt(game_thread, -1, ue::Object(live)));
  });
}

TEST_CASE("a level's actors are read in place, checked, skipping holes and dead entries") {
  Classes c;
  FakeEngine& f = c.fake;
  // Dumper-7's SDK of Steam 1.53.93354 (Engine_classes.hpp): ULevel::Actors, a TArray at +0xA0.
  constexpr Address kActors = 0xA0;
  const Address level_class = f.MakeClass("Level", f.ObjectClass(), 0xB0);
  const Address level = f.AddObject("PersistentLevel", level_class);
  const Address other_level = f.AddObject("OtherLevel", level_class);
  const Address outside = f.AddObject("Outside", c.game_engine, other_level);
  const Address dying = f.AddObject("Dying", c.game_engine, level, 0, FakeEngine::kIfPendingKill);
  const Address wanted = f.AddObject("Wanted", c.game_engine, level);
  const Address not_an_object = c.memory.Allocate(0x40);  // its "slot" holds something else
  c.memory.Write<int32_t>(not_an_object + FakeEngine::kObjectIndex,
                          ue::ObjectIndex(ue::Object(wanted)));
  const std::array<Address, 6> entries = {0, outside, dying, not_an_object, 0x10, wanted};
  const Address data = c.memory.Allocate(entries.size() * sizeof(Address));
  for (std::size_t i = 0; i < entries.size(); ++i) c.memory.Write(data + (i * 8), entries.at(i));
  const auto set = [&](Address array, int32_t num, int32_t max) {
    c.memory.Write(level + kActors, array);
    c.memory.Write(level + kActors + 8, num);
    c.memory.Write(level + kActors + 12, max);
  };
  std::vector<Address> seen;
  const auto match = [&](ue::Object actor) {
    seen.push_back(actor.Address());
    return actor.Address() == wanted;
  };

  OnGameThread([&](ue::GameThread game_thread) {
    set(data, 6, 8);
    const auto found = ue::FindLevelActor(game_thread, ue::Object(level), 64, match);
    REQUIRE(found.has_value());
    CHECK_EQ(found.value_or(ue::Object()).Address(), wanted);
    // Only the live entry of this level reached the match: no hole, other level, dying object,
    // non-object or unreadable address.
    CHECK_EQ(seen, std::vector<Address>{wanted});

    // A count over the capacity or the cap, a negative one, or data missing: nothing is read.
    for (const auto& [num, max, cap] :
         {std::tuple{9, 8, 64}, std::tuple{6, 100, 64}, std::tuple{-1, 8, 64}}) {
      CAPTURE(num);
      CAPTURE(max);
      set(data, num, max);
      seen.clear();
      CHECK_FALSE(ue::FindLevelActor(game_thread, ue::Object(level), cap, match).has_value());
      CHECK(seen.empty());
    }
    set(0, 6, 8);
    CHECK_FALSE(ue::FindLevelActor(game_thread, ue::Object(level), 64, match).has_value());
    set(0x10, 6, 8);  // unreadable data
    CHECK_FALSE(ue::FindLevelActor(game_thread, ue::Object(level), 64, match).has_value());
    CHECK(seen.empty());

    // An empty level finds nothing, without failing.
    set(0, 0, 0);
    const auto none = ue::FindLevelActor(game_thread, ue::Object(level), 64, match);
    REQUIRE(none.has_value());
    CHECK_FALSE(none.value_or(ue::Object(1)));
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

    CHECK_EQ(skipped, 2);
    CHECK_EQ(std::ranges::find(seen, loading), seen.end());
    CHECK_EQ(std::ranges::find(seen, dying), seen.end());
    CHECK_EQ(seen.back(), live);
    CHECK_EQ(ue::FindInstance(game_thread, ue::Class(c.game_engine)).Address(), live);
  });
}

TEST_CASE("iteration stops when the callback says so") {
  const Classes c;
  OnGameThread([&](ue::GameThread game_thread) {
    int calls = 0;
    ue::ForEachObject(game_thread, [&](ue::Object) { return ++calls < 3; });
    CHECK_EQ(calls, 3);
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
  REQUIRE_EQ(properties.size(), 2);
  CHECK_EQ(properties[0].name, "Health");
  CHECK_EQ(properties[0].type, "IntProperty");
  CHECK_EQ(properties[0].offset, 0x30);
  CHECK_EQ(properties[0].size, 4);
  CHECK_EQ(properties[0].flags, 0x5);
  CHECK_EQ(properties[1].name, "bNetLoadOnClient");
  CHECK_EQ(properties[1].offset, 0x8D);
  CHECK_EQ(properties[1].bit_mask, 0x02);

  CHECK(ue::Properties(ue::Struct(pawn)).empty());                 // own fields only
  CHECK_EQ(ue::PropertyOffset(ue::Struct(pawn), "Health"), 0x30);  // inherited
  CHECK_EQ(ue::PropertyOffset(ue::Struct(pawn), "Mana"), -1);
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
  REQUIRE_EQ(values.size(), 2);
  CHECK_EQ(values[0].name, "EAppNetworkMode::Online");
  CHECK_EQ(values[0].value, 0);
  CHECK_EQ(values[1].name, "EAppNetworkMode::Offline");
  CHECK_EQ(values[1].value, 1);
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
    CHECK_EQ(function.Address(), d.function);
    CHECK_EQ(ue::FindFunction(game_thread, "PlayerCharacterHelper:IsDying"), function);
    CHECK_FALSE(ue::FindFunction(game_thread, "CharacterHelper:IsAlive"));
    CHECK_FALSE(ue::FindFunction(game_thread, "IsDying"));

    const ue::FunctionInfo info = ue::ReadFunctionInfo(function);
    CHECK_EQ(info.flags, 0x14022401);
    CHECK_EQ(info.parms_size, 9);
    CHECK_EQ(info.return_offset, 8);
    CHECK_EQ(info.func, d.stub);
    CHECK_EQ(info.native, d.stub + 5 + 0x1000);

    REQUIRE_EQ(ue::Functions(ue::Struct(d.helper)).size(), 1);
    CHECK(ue::Functions(ue::Struct(subclass)).empty());
  });
}

TEST_CASE("a function's parameters are set by name, and checked") {
  const IsDying d;
  ue::Params params{ue::Function(d.function)};
  CHECK_EQ(params.Bytes().size(), 9);

  const ue::Object pawn(0x7FF6'1234'5678);
  REQUIRE(params.Set("target", pawn));
  uint64_t written = 0;
  std::memcpy(&written, params.Bytes().data(), 8);
  CHECK_EQ(written, 0x7FF6'1234'5678);

  const Result<void> unknown = params.Set("victim", pawn);
  REQUIRE_FALSE(unknown);
  CHECK_EQ(unknown.error().message, "IsDying has no parameter victim");

  const Result<void> too_big = params.Set("ReturnValue", uint64_t{1});
  REQUIRE_FALSE(too_big);
  CHECK_EQ(too_big.error().message, "IsDying's parameter ReturnValue is 1 bytes, not 8");

  params.Bytes()[8] = std::byte{1};
  CHECK_EQ(params.ReturnValue<bool>(), Result<bool>(true));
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
  CHECK_EQ(local.error().message, "Add_IntInt has no parameter Temp");

  const Result<void> wide = params.Set("A", int64_t{2});  // fits the block, not the parameter
  REQUIRE_FALSE(wide);
  CHECK_EQ(wide.error().message, "Add_IntInt's parameter A is 4 bytes, not 8");

  int32_t b = 0;
  std::memcpy(&b, params.Bytes().subspan(4).data(), 4);
  CHECK_EQ(b, 3);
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

  CHECK_EQ(called.object, helper_default);
  CHECK_EQ(called.function, d.function);
  CHECK_EQ(called.params, params.Bytes().data());
  CHECK_EQ(params.ReturnValue<bool>(), Result<bool>(true));
}

TEST_CASE("jmp stubs are followed, at most three") {
  test::FakeMemory memory;
  const Address code = memory.Allocate(32);
  for (Address at = code; at < code + 20; at += 5) {  // four jmps, each to the next
    memory.Write<uint8_t>(at, 0xE9);
    memory.Write<int32_t>(at + 1, 0);
  }

  CHECK_EQ(ue::FollowJmps(code + 15), code + 20);
  CHECK_EQ(ue::FollowJmps(code), code + 15);  // the fourth is left alone
  CHECK_EQ(ue::FollowJmps(code + 20), code + 20);
}

}  // namespace cvap
