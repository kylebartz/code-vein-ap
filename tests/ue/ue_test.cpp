#include "ue/ue.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include <doctest/doctest.h>

#include "base/error.hpp"
#include "base/memory.hpp"
#include "support/fake_memory.hpp"
#include "ue/fake_engine.hpp"
#include "ue/game_thread.hpp"
#include "ue/task_queue.hpp"

namespace cvap {

namespace {

using namespace std::chrono_literals;
using memory::Address;
using test::FakeEngine;

// Runs fn with a GameThread token: on this thread, as the queue's own.
void on_game_thread(const std::function<void(ue::GameThread)>& fn) {
  ue::TaskQueue queue;
  queue.run_queued();
  REQUIRE(queue.run(fn, 1s));
}

// A fake engine set as the engine layer's globals for one test.
struct Engine {
  test::FakeMemory memory;
  FakeEngine fake{memory};
  Engine() { ue::set_globals(fake.globals()); }
};

// The engine's classes: Engine <- GameEngine <- AppGameEngine, in /Script/Engine.
struct Classes : Engine {
  Address engine_package = fake.object("/Script/Engine", fake.package_class());
  Address engine = fake.make_class("Engine", fake.object_class(), 0x40, engine_package);
  Address game_engine = fake.make_class("GameEngine", engine, 0x50, engine_package);
  Address app_game_engine = fake.make_class("AppGameEngine", game_engine, 0x60, engine_package);
};

}  // namespace

TEST_CASE("names come from the pool, with the number as a suffix") {
  Engine e;
  const int game_engine = e.fake.name("GameEngine");
  const int wide = e.fake.wide_name(u"Grüße€");

  CHECK(ue::started());
  CHECK(ue::name(0) == "None");
  CHECK(ue::name(game_engine) == "GameEngine");
  CHECK(ue::name(game_engine, 1) == "GameEngine_0");  // Number 1 is _0, as the engine prints
  CHECK(ue::name(game_engine, 3) == "GameEngine_2");
  CHECK(ue::name(wide) ==
        "Gr\xC3\xBC\xC3\x9F"
        "e\xE2\x82\xAC");  // UTF-8 by hand
  CHECK(ue::name(100000).empty());
  CHECK(ue::name(-1).empty());
}

TEST_CASE("an empty name pool or object array means the engine hasn't started") {
  test::FakeMemory memory;
  ue::set_globals({.gnames = memory.allocate(8), .guobjectarray = 0, .process_event_slot = 0});
  CHECK_FALSE(ue::started());
  CHECK(ue::name(0).empty());
}

TEST_CASE("an object's name, class and path as the engine prints them") {
  Classes c;
  FakeEngine& f = c.fake;
  // research/engine.md: /Game/Maps/MainGame.MainGame:PersistentLevel.BP_Player_C_0, where the
  // level is a subobject of the world, a top-level object of the map package.
  const Address map = f.object("/Game/Maps/MainGame", f.package_class());
  const Address world = f.object("MainGame", f.make_class("World", f.object_class()), map);
  const Address level = f.object("PersistentLevel", f.make_class("Level", f.object_class()), world);
  const Address player_class = f.make_class("BP_Player_C", f.object_class());
  const Address player = f.object("BP_Player_C", player_class, level);
  f.memory().write<std::int32_t>(player + FakeEngine::kObjectName + 4, 1);  // Number 1: _0

  CHECK(ue::path(ue::Object(player)) ==
        "/Game/Maps/MainGame.MainGame:PersistentLevel.BP_Player_C_0");
  CHECK(ue::path(ue::Object(c.game_engine)) == "/Script/Engine.GameEngine");
  CHECK(ue::object_name(ue::Object(player)) == "BP_Player_C_0");
  CHECK(ue::class_name(ue::Object(player)) == "BP_Player_C");

  CHECK(ue::object_name(ue::Object()) == "None");
  CHECK(ue::path(ue::Object()) == "None");
}

TEST_CASE("classes, their supers, and what an object is") {
  Classes c;
  FakeEngine& f = c.fake;
  const Address engine = f.object("AppGameEngine", c.app_game_engine);
  const Address default_engine = f.object("Default__AppGameEngine", c.app_game_engine,
                                          c.engine_package, FakeEngine::kRfClassDefaultObject);

  on_game_thread([&](ue::GameThread game_thread) {
    const ue::Class game_engine = ue::find_class(game_thread, "GameEngine");
    CHECK(game_engine.address() == c.game_engine);
    CHECK_FALSE(ue::find_class(game_thread, "NoSuchClass"));
    CHECK_FALSE(ue::find_class(game_thread, "AppGameEngine_C"));

    CHECK(ue::is_class(game_engine));
    CHECK_FALSE(ue::is_class(ue::Object(engine)));
    CHECK(ue::as_class(ue::Object(engine)) == ue::Class());
    CHECK(ue::super_class(ue::Class(c.app_game_engine)) == game_engine);
    CHECK(ue::is_a(ue::Object(engine), game_engine));
    CHECK_FALSE(ue::is_a(ue::Object(c.engine_package), game_engine));

    CHECK(ue::find_instance(game_thread, game_engine).address() == engine);
    CHECK(ue::default_object(game_thread, ue::Class(c.app_game_engine)).address() ==
          default_engine);
    CHECK(ue::is_default_object(ue::Object(default_engine)));

    CHECK(ue::struct_size(game_engine) == 0x50);
    CHECK(ue::struct_alignment(game_engine) == 8);
  });
}

TEST_CASE("the load guard leaves out objects being loaded or destroyed") {
  Classes c;
  FakeEngine& f = c.fake;
  const Address loading =
      f.object("Loading", c.game_engine, 0, FakeEngine::kRfNeedLoad);  // object flags
  const Address dying =
      f.object("Dying", c.game_engine, 0, 0, FakeEngine::kIfPendingKill);  // the item's flags
  const Address live = f.object("Live", c.game_engine);

  on_game_thread([&](ue::GameThread game_thread) {
    std::vector<Address> seen;
    const int skipped = ue::for_each_object(game_thread, [&](ue::Object object) {
      seen.push_back(object.address());
      return true;
    });

    CHECK(skipped == 2);
    CHECK(std::ranges::find(seen, loading) == seen.end());
    CHECK(std::ranges::find(seen, dying) == seen.end());
    CHECK(seen.back() == live);
    CHECK(ue::find_instance(game_thread, ue::Class(c.game_engine)).address() == live);
  });
}

TEST_CASE("iteration stops when the callback says so") {
  const Classes c;
  on_game_thread([&](ue::GameThread game_thread) {
    int calls = 0;
    ue::for_each_object(game_thread, [&](ue::Object) { return ++calls < 3; });
    CHECK(calls == 3);
  });
}

TEST_CASE("properties, with a bitfield bool's byte and bit") {
  Classes c;
  FakeEngine& f = c.fake;
  const Address int_property = f.make_class("IntProperty", f.object_class());
  const Address bool_property = f.make_class("BoolProperty", f.object_class());
  const Address actor = f.make_class("Actor", f.object_class(), 0x328);
  f.property(actor, "Health", int_property, 0x30, 4, 0x5);
  // research/engine.md: Actor.bNetLoadOnClient at 0x8C + ByteOffset 1, bit 0x02.
  const Address flag = f.property(actor, "bNetLoadOnClient", bool_property, 0x8C, 1);
  f.memory().write<std::uint8_t>(flag + FakeEngine::kBoolByteOffset, 1);
  f.memory().write<std::uint8_t>(flag + FakeEngine::kBoolFieldMask, 0x02);
  const Address pawn = f.make_class("Pawn", actor, 0x400);

  const std::vector<ue::PropertyInfo> properties = ue::properties(ue::Struct(actor));
  REQUIRE(properties.size() == 2);
  CHECK(properties[0].name == "Health");
  CHECK(properties[0].type == "IntProperty");
  CHECK(properties[0].offset == 0x30);
  CHECK(properties[0].size == 4);
  CHECK(properties[0].flags == 0x5);
  CHECK(properties[1].name == "bNetLoadOnClient");
  CHECK(properties[1].offset == 0x8D);
  CHECK(properties[1].bit_mask == 0x02);

  CHECK(ue::properties(ue::Struct(pawn)).empty());                 // own fields only
  CHECK(ue::property_offset(ue::Struct(pawn), "Health") == 0x30);  // inherited
  CHECK(ue::property_offset(ue::Struct(pawn), "Mana") == -1);
}

TEST_CASE("an enum's names and values") {
  Engine e;
  FakeEngine& f = e.fake;
  // research/engine.md: EAppNetworkMode, Online 0, Offline 1.
  const Address enumeration = f.object("EAppNetworkMode", f.make_class("Enum", f.object_class()));
  const Address pairs = f.memory().allocate(32);
  f.memory().write<std::int32_t>(pairs, f.name("EAppNetworkMode::Online"));
  f.memory().write<std::int64_t>(pairs + 8, 0);
  f.memory().write<std::int32_t>(pairs + 16, f.name("EAppNetworkMode::Offline"));
  f.memory().write<std::int64_t>(pairs + 24, 1);
  f.memory().write(enumeration + FakeEngine::kEnumNames, pairs);
  f.memory().write<std::int32_t>(enumeration + FakeEngine::kEnumNames + 8, 2);

  CHECK(ue::as_enum(ue::Object(enumeration)));
  const std::vector<ue::EnumValue> values = ue::enum_values(ue::Enum(enumeration));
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
  Address object_property = fake.make_class("ObjectProperty", fake.object_class());
  Address bool_property = fake.make_class("BoolProperty", fake.object_class());
  Address helper = fake.make_class("CharacterHelper", fake.object_class());
  Address stub = fake.memory().allocate(16);
  Address function = fake.function(helper, "IsDying", 0x14022401, 9, 8, stub);
  Address target = fake.property(function, "target", object_property, 0, 8, 0x80);
  Address return_value = fake.property(function, "ReturnValue", bool_property, 8, 1, 0x480);

  IsDying() {
    // jmp rel32 to stub + 5 + 0x1000.
    fake.memory().write<std::uint8_t>(stub, 0xE9);
    fake.memory().write<std::int32_t>(stub + 1, 0x1000);
    fake.memory().write<std::uint8_t>(return_value + FakeEngine::kBoolFieldMask, 0xFF);
  }
};

}  // namespace

TEST_CASE("a function by Class:Function, and what reflection says of it") {
  IsDying d;
  const Address subclass = d.fake.make_class("PlayerCharacterHelper", d.helper);
  on_game_thread([&](ue::GameThread game_thread) {
    const ue::Function function = ue::find_function(game_thread, "CharacterHelper:IsDying");
    CHECK(function.address() == d.function);
    CHECK(ue::find_function(game_thread, "PlayerCharacterHelper:IsDying") == function);
    CHECK_FALSE(ue::find_function(game_thread, "CharacterHelper:IsAlive"));
    CHECK_FALSE(ue::find_function(game_thread, "IsDying"));

    const ue::FunctionInfo info = ue::function_info(function);
    CHECK(info.flags == 0x14022401);
    CHECK(info.parms_size == 9);
    CHECK(info.return_offset == 8);
    CHECK(info.func == d.stub);
    CHECK(info.native == d.stub + 5 + 0x1000);

    REQUIRE(ue::functions(ue::Struct(d.helper)).size() == 1);
    CHECK(ue::functions(ue::Struct(subclass)).empty());
  });
}

TEST_CASE("a function's parameters are set by name, and checked") {
  const IsDying d;
  ue::Params params{ue::Function(d.function)};
  CHECK(params.bytes().size() == 9);

  const ue::Object pawn(0x7FF6'1234'5678);
  REQUIRE(params.set("target", pawn));
  std::uint64_t written = 0;
  std::memcpy(&written, params.bytes().data(), 8);
  CHECK(written == 0x7FF6'1234'5678);

  const Result<void> unknown = params.set("victim", pawn);
  REQUIRE_FALSE(unknown);
  CHECK(unknown.error().message == "IsDying has no parameter victim");

  const Result<void> too_big = params.set("ReturnValue", std::uint64_t{1});
  REQUIRE_FALSE(too_big);
  CHECK(too_big.error().message == "IsDying's parameter ReturnValue is 1 bytes, not 8");

  params.bytes()[8] = std::byte{1};
  CHECK(params.return_value<bool>() == Result<bool>(true));
}

TEST_CASE("only parameters are set, and only with a value that fits") {
  Classes c;
  FakeEngine& f = c.fake;
  // KismetMathLibrary:Add_IntInt(A, B) -> int: three 4-byte parameters (CPF_Parm 0x80, the
  // return also CPF_ReturnParm 0x400), and a local that isn't one (no CPF_Parm).
  const Address int_property = f.make_class("IntProperty", f.object_class());
  const Address library = f.make_class("KismetMathLibrary", f.object_class());
  const Address add = f.function(library, "Add_IntInt", 0x14022401, 16, 8, 0);
  f.property(add, "A", int_property, 0, 4, 0x80);
  f.property(add, "B", int_property, 4, 4, 0x80);
  f.property(add, "ReturnValue", int_property, 8, 4, 0x480);
  f.property(add, "Temp", int_property, 12, 4, 0);

  ue::Params params{ue::Function(add)};
  REQUIRE(params.set("A", std::int32_t{2}));
  REQUIRE(params.set("B", std::int32_t{3}));

  const Result<void> local = params.set("Temp", std::int32_t{1});
  REQUIRE_FALSE(local);
  CHECK(local.error().message == "Add_IntInt has no parameter Temp");

  const Result<void> wide = params.set("A", std::int64_t{2});  // fits the block, not the parameter
  REQUIRE_FALSE(wide);
  CHECK(wide.error().message == "Add_IntInt's parameter A is 4 bytes, not 8");

  std::int32_t b = 0;
  std::memcpy(&b, params.bytes().subspan(4).data(), 4);
  CHECK(b == 3);
}

namespace {

// The game's ProcessEvent, as the test sees it: what it was called with.
struct Called {
  Address object = 0, function = 0;
  void* params = nullptr;
};
Called called;
void process_event(Address object, Address function, void* params) {
  called = {.object = object, .function = function, .params = params};
  std::span(static_cast<std::byte*>(params), 9)[8] = std::byte{1};  // IsDying returns true
}

}  // namespace

TEST_CASE("a call goes through the object's ProcessEvent vtable slot") {
  IsDying d;
  // research/engine.md: calls go through vtable slot 0x3F.
  const Address vtable = d.fake.memory().allocate(std::size_t{0x40} * 8);
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- a function as the game has it
  const auto process_event_address = reinterpret_cast<Address>(&process_event);
  d.fake.memory().write(vtable + (Address{0x3F} * 8), process_event_address);
  const Address helper_default = d.fake.object("Default__CharacterHelper", d.helper);
  d.fake.memory().write(helper_default, vtable);
  ue::Params params{ue::Function(d.function)};

  on_game_thread([&](ue::GameThread game_thread) {
    ue::call(game_thread, ue::Object(helper_default), params);
  });

  CHECK(called.object == helper_default);
  CHECK(called.function == d.function);
  CHECK(called.params == params.bytes().data());
  CHECK(params.return_value<bool>() == Result<bool>(true));
}

TEST_CASE("jmp stubs are followed, at most three") {
  test::FakeMemory memory;
  const Address code = memory.allocate(32);
  for (Address at = code; at < code + 20; at += 5) {  // four jmps, each to the next
    memory.write<std::uint8_t>(at, 0xE9);
    memory.write<std::int32_t>(at + 1, 0);
  }

  CHECK(ue::follow_jmps(code + 15) == code + 20);
  CHECK(ue::follow_jmps(code) == code + 15);  // the fourth is left alone
  CHECK(ue::follow_jmps(code + 20) == code + 20);
}

}  // namespace cvap
