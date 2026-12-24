// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/declare.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "doctest/doctest.h"

#include "base/error.h"
#include "base/memory.h"
#include "support/fake_memory.h"
#include "ue/containers.h"
#include "ue/fake_engine.h"
#include "ue/game_thread.h"
#include "ue/task_queue.h"
#include "ue/ue.h"

namespace cvap {

namespace {

using memory::Address;
using test::FakeEngine;

// EPropertyFlags and EFunctionFlags (UE 4.18): CPF_Parm, CPF_ReturnParm; FUNC_Native,
// FUNC_Static.
constexpr uint64_t kParm = 0x80;
constexpr uint64_t kReturnParm = 0x480;
constexpr uint32_t kNativeStatic = 0x400 | 0x2000;
constexpr uint32_t kNative = 0x400;

// Runs fn with a GameThread token: on this thread, as the queue's own.
void OnGameThread(const std::function<void(ue::GameThread)>& fn) {
  ue::TaskQueue queue;
  queue.RunQueued();
  REQUIRE(queue.Run(fn, std::chrono::seconds(1)));
}

std::vector<std::string> Resolve(ue::Declarations& group) {
  std::vector<std::string> messages;
  OnGameThread([&](ue::GameThread game_thread) {
    std::array groups = {&group};
    for (const Error& error : ue::Resolve(game_thread, groups).errors) {
      messages.push_back(error.message);
    }
  });
  return messages;
}

// research/engine.md's UGameProgressFlagTable, in a fake engine: BoolMap, a TMap<FString, bool>
// at 0x88 whose element is 0x20 bytes with the value at 0x10 ("Containers"); ValMap the same with
// int32 values at 0x38; FlagTable, a TArray of 0x30-byte STR_ProgressFlagData at 0x28; and two
// fields of the fake's own, a bitfield bool and an int inherited from a super.
struct FlagTableEngine {
  test::FakeMemory memory;
  FakeEngine fake{memory};

  Address str = fake.PropertyClass("StrProperty");
  Address boolean = fake.PropertyClass("BoolProperty");
  Address integer = fake.PropertyClass("IntProperty");
  Address map_property = fake.PropertyClass("MapProperty");
  Address array_property = fake.PropertyClass("ArrayProperty");
  Address struct_property = fake.PropertyClass("StructProperty");

  Address base = fake.MakeClass("ProgressBase", fake.ObjectClass(), 0x28);
  Address table = fake.MakeClass("GameProgressFlagTable", base, 0x190);
  Address flag_data = fake.MakeStruct("STR_ProgressFlagData", 0x30);

  FlagTableEngine() {
    ue::SetGlobals(fake.Globals());
    fake.AddProperty(base, "Revision", integer, 0x24, 4);
    AddMap("ValMap", 0x38, integer, 4);
    AddMap("BoolMap", 0x88, boolean, 1);
    const Address flags = fake.AddProperty(table, "FlagTable", array_property, 0x28, 16);
    const Address inner = fake.AddInnerProperty(flags, "FlagTable", struct_property, 0, 0x30);
    memory.Write(flags + FakeEngine::kPropertyInner, inner);
    memory.Write(inner + FakeEngine::kPropertyInner, flag_data);
    fake.AddProperty(flag_data, "Symbol", str, 0, 16);
    // A bitfield bool: byte 0xF0, bit 0x04 (the fake object is 0x100 bytes).
    const Address dirty = fake.AddProperty(table, "bDirty", boolean, 0xF0, 1);
    memory.Write<uint8_t>(dirty + FakeEngine::kBoolFieldMask, 0x04);
  }

  // A TMap<FString, V> property: FString keys, the value at 0x10 of a 0x20-byte element.
  Address AddMap(std::string_view name, int32_t offset, Address value_type, int32_t value_size) {
    const Address map = fake.AddProperty(table, name, map_property, offset, 0x50);
    const Address key = fake.AddInnerProperty(map, "Key", str, 0, 16);
    const Address value = fake.AddInnerProperty(map, name, value_type, 0x10, value_size);
    memory.Write(map + FakeEngine::kPropertyInner, key);
    memory.Write(map + FakeEngine::kMapValueProperty, value);
    memory.Write<int32_t>(map + FakeEngine::kMapValueOffset, 0x10);
    memory.Write<int32_t>(map + FakeEngine::kMapElementSize, 0x20);
    return map;
  }
};

struct FlagData : ue::Bind {
  static constexpr std::string_view kName = "STR_ProgressFlagData";
  explicit FlagData(ue::Declarations& group) : Bind(group, kName, Kind::kStruct) {}
  ue::Field<ue::FString> symbol{*this, "Symbol"};
};

struct FlagTable : ue::Bind {
  explicit FlagTable(ue::Declarations& group) : Bind(group, "GameProgressFlagTable") {}
  ue::Field<ue::TMap<ue::FString, bool>> bool_map{*this, "BoolMap"};
  ue::Field<ue::TMap<ue::FString, int32_t>> val_map{*this, "ValMap"};
  ue::Field<ue::TArray<ue::StructRef<FlagData>>> flag_table{*this, "FlagTable"};
  ue::Field<bool> dirty{*this, "bDirty"};
  ue::Field<int32_t> revision{*this, "Revision"};  // inherited
};

struct FlagTypes {
  ue::Declarations group{"flags"};
  FlagTable table{group};
  FlagData data{group};
};

}  // namespace

TEST_CASE("declarations resolve, and their fields read through them") {
  FlagTableEngine e;
  test::FakeMemory& memory = e.memory;
  FlagTypes types;
  CHECK_FALSE(types.group.Ready());  // before resolving

  CHECK_EQ(Resolve(types.group), std::vector<std::string>{});
  REQUIRE(types.group.Ready());
  CHECK_EQ(types.table.Type().Address(), e.table);
  CHECK_EQ(types.data.Type().Address(), e.flag_data);

  // An instance: Revision 7, every bit of bDirty's byte set but its own, one BoolMap entry, one
  // FlagTable element.
  const Address instance = e.fake.AddObject("GameProgressFlagTable_0", e.table);
  memory.Write<int32_t>(instance + 0x24, 7);
  memory.Write<uint8_t>(instance + 0xF0, 0xFB);
  const Address element = memory.Allocate(0x20);
  const Address text = memory.Allocate(32);
  memory.WriteU16string(text, u"Boss_St02");
  memory.Write(element, text);
  memory.Write<int32_t>(element + 8, 10);
  memory.Write<uint8_t>(element + 0x10, 1);
  memory.Write(instance + 0x88, element);
  memory.Write<int32_t>(instance + 0x88 + 8, 1);
  memory.Write<uint32_t>(instance + 0x88 + 0x10, 1);  // slot 0 occupied, inline bits
  const Address data = memory.Allocate(0x30);
  memory.Write(data, text);
  memory.Write<int32_t>(data + 8, 10);
  memory.Write(instance + 0x28, data);
  memory.Write<int32_t>(instance + 0x28 + 8, 1);

  const ue::Object table(instance);
  CHECK_EQ(types.table.revision.Read(table), 7);
  CHECK_FALSE(types.table.dirty.Read(table));
  memory.Write<uint8_t>(instance + 0xF0, 0x04);
  CHECK(types.table.dirty.Read(table));
  const ue::TMap<ue::FString, bool> flags = types.table.bool_map.Read(table);
  REQUIRE_EQ(flags.Num(), 1);
  CHECK_EQ((*flags.begin()).key.Text(), "Boss_St02");
  CHECK((*flags.begin()).value);
  CHECK(types.table.val_map.Read(table).Empty());
  const ue::TArray<ue::StructRef<FlagData>> rows = types.table.flag_table.Read(table);
  REQUIRE_EQ(rows.Num(), 1);
  CHECK_EQ(types.data.symbol.Read(rows[0]).Text(), "Boss_St02");
}

TEST_CASE("a missing class is one failure, and its group is refused") {
  const FlagTableEngine e;
  ue::Declarations group("flags");
  struct Missing : ue::Bind {
    explicit Missing(ue::Declarations& g) : Bind(g, "NoSuchClass") {}
    ue::Field<int32_t> a{*this, "A"};
    ue::Field<int32_t> b{*this, "B"};
  };
  const Missing missing(group);
  const FlagTable table(group);

  const std::vector<std::string> errors = Resolve(group);
  REQUIRE_EQ(errors.size(), 1);
  CHECK_EQ(errors[0], "flags: NoSuchClass: no class of that name (so neither are its 2 members)");
  const Result<void> ready = group.Ready();
  REQUIRE_FALSE(ready);
  CHECK_EQ(ready.error().message, "flags: 3 declarations didn't resolve (see the log)");
  CHECK(table.revision.Problem().empty());  // the rest still resolved
}

TEST_CASE("a struct isn't a class, nor a class a struct") {
  const FlagTableEngine e;
  ue::Declarations group("flags");
  const ue::Bind as_class(group, "STR_ProgressFlagData");
  const ue::Bind as_struct(group, "GameProgressFlagTable", ue::Bind::Kind::kStruct);

  const std::vector<std::string> errors = Resolve(group);
  REQUIRE_EQ(errors.size(), 2);
  CHECK_EQ(errors[0],
           "flags: STR_ProgressFlagData: no class of that name (so neither are its 0 members)");
  CHECK_EQ(errors[1],
           "flags: GameProgressFlagTable: no struct of that name (so neither are its 0 members)");
}

namespace {
// A struct declaration naming a class: what FlagTable's elements are not.
struct TableAsStruct {
  static constexpr std::string_view kName = "GameProgressFlagTable";
};
}  // namespace

TEST_CASE("a property that is missing, of another type, or of another size fails") {
  FlagTableEngine e;
  // A ByteProperty of 4 bytes: the right class, the wrong size.
  e.fake.AddProperty(e.table, "Wide", e.fake.PropertyClass("ByteProperty"), 0x30, 4);
  ue::Declarations group("flags");
  struct Wrong : ue::Bind {
    explicit Wrong(ue::Declarations& g) : Bind(g, "GameProgressFlagTable") {}
    ue::Field<int32_t> missing{*this, "TempBoolMap"};
    ue::Field<bool> revision{*this, "Revision"};
    ue::Field<uint8_t> wide{*this, "Wide"};
    ue::Field<ue::TMap<ue::FString, bool>> val_map{*this, "ValMap"};
    ue::Field<ue::TArray<ue::StructRef<TableAsStruct>>> flag_table{*this, "FlagTable"};
  };
  const Wrong wrong(group);

  const std::vector<std::string> errors = Resolve(group);
  REQUIRE_EQ(errors.size(), 5);
  CHECK_EQ(errors[0], "flags: GameProgressFlagTable.TempBoolMap: no such property");
  CHECK_EQ(errors[1], "flags: GameProgressFlagTable.Revision: is IntProperty, declared bool");
  CHECK_EQ(errors[2], "flags: GameProgressFlagTable.Wide: is 4 bytes, declared uint8 (1 bytes)");
  CHECK_EQ(errors[3],
           "flags: GameProgressFlagTable.ValMap: TMap<FString, bool>'s value is IntProperty, "
           "declared bool");
  CHECK_EQ(errors[4],
           "flags: GameProgressFlagTable.FlagTable: TArray<GameProgressFlagTable>'s element is "
           "the struct STR_ProgressFlagData, declared GameProgressFlagTable");
  CHECK_EQ(wrong.revision.Problem(), "is IntProperty, declared bool");
  CHECK_FALSE(group.Ready());
}

namespace {

// research/engine.md's CharacterHelper:IsDying(target: Object) -> bool (static, native: 9 bytes,
// the return at 8) and KismetMathLibrary:Add_IntInt(A, B) -> int32, here a member function of a
// fake class, and a Log(Text: FString, Times: int32) that returns nothing.
struct FunctionEngine {
  test::FakeMemory memory;
  FakeEngine fake{memory};
  Address object = fake.PropertyClass("ObjectProperty");
  Address boolean = fake.PropertyClass("BoolProperty");
  Address integer = fake.PropertyClass("IntProperty");
  Address str = fake.PropertyClass("StrProperty");
  Address helper = fake.MakeClass("CharacterHelper", fake.ObjectClass());
  // An instance before the default object, which Resolve must not take for it.
  Address instance = fake.AddObject("CharacterHelper_0", helper);
  Address helper_default =
      fake.AddObject("Default__CharacterHelper", helper, 0, FakeEngine::kRfClassDefaultObject);
  Address is_dying = fake.AddFunction(helper, "IsDying", kNativeStatic, 9, 8, 0);
  Address add = fake.AddFunction(helper, "Add_IntInt", kNative, 12, 8, 0);
  Address log = fake.AddFunction(helper, "Log", kNativeStatic, 20, 0xFFFF, 0);
  Address vtable = memory.Allocate(std::size_t{0x40} * 8);

  FunctionEngine() {
    ue::SetGlobals(fake.Globals());
    fake.AddProperty(is_dying, "target", object, 0, 8, kParm);
    const Address dying = fake.AddProperty(is_dying, "ReturnValue", boolean, 8, 1, kReturnParm);
    memory.Write<uint8_t>(dying + FakeEngine::kBoolFieldMask, 0xFF);
    fake.AddProperty(add, "A", integer, 0, 4, kParm);
    fake.AddProperty(add, "B", integer, 4, 4, kParm);
    fake.AddProperty(add, "ReturnValue", integer, 8, 4, kReturnParm);
    fake.AddProperty(log, "Text", str, 0, 16, kParm);
    fake.AddProperty(log, "Times", integer, 16, 4, kParm);
  }

  // Gives `on` a vtable whose ProcessEvent slot (0x3F, research/engine.md) is `process_event`.
  void SetProcessEvent(Address on, void (*process_event)(Address, Address, void*)) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- a function as the game has it
    memory.Write(vtable + (Address{0x3F} * 8), reinterpret_cast<Address>(process_event));
    memory.Write(on, vtable);
  }
};

struct Helper : ue::Bind {
  explicit Helper(ue::Declarations& group) : Bind(group, "CharacterHelper") {}
  ue::StaticFunction<bool(ue::Object target)> is_dying{*this, "IsDying", {"target"}};
  ue::MemberFunction<int32_t(int32_t a, int32_t b)> add{*this, "Add_IntInt", {"A", "B"}};
  ue::StaticFunction<void(ue::FString text, int32_t times)> log{*this, "Log", {"Text", "Times"}};
};

// What the fake ProcessEvent was called with.
struct Seen {
  Address object = 0, function = 0;
  std::vector<std::byte> params;
  std::u16string text;
};
Seen seen;

// IsDying: true if the target is 0x1000.
void IsDyingEvent(Address object, Address function, void* params) {
  const std::span bytes(static_cast<std::byte*>(params), 9);
  seen = {
      .object = object, .function = function, .params = {bytes.begin(), bytes.end()}, .text = {}};
  Address target = 0;
  std::memcpy(&target, bytes.data(), 8);
  bytes[8] = std::byte{target == 0x1000 ? uint8_t{1} : uint8_t{0}};
}

// Add_IntInt: A + B into the return value.
void AddEvent(Address object, Address function, void* params) {
  const std::span bytes(static_cast<std::byte*>(params), 12);
  seen = {.object = object, .function = function, .params = {}, .text = {}};
  int32_t a = 0;
  int32_t b = 0;
  std::memcpy(&a, bytes.data(), 4);
  std::memcpy(&b, bytes.subspan(4).data(), 4);
  const int32_t sum = a + b;
  std::memcpy(bytes.subspan(8).data(), &sum, 4);
}

// Log: copies the FString's text, as the game's thunk would.
void LogEvent(Address object, Address function, void* params) {
  const std::span bytes(static_cast<std::byte*>(params), 20);
  Address data = 0;
  int32_t num = 0;
  std::memcpy(&data, bytes.data(), 8);
  std::memcpy(&num, bytes.subspan(8).data(), 4);
  seen = {.object = object,
          .function = function,
          .params = {bytes.begin(), bytes.end()},
          .text = {memory::Pointer<const char16_t>(data), static_cast<std::size_t>(num - 1)}};
}

}  // namespace

TEST_CASE("typed calls go through ProcessEvent, statics on the default object") {
  FunctionEngine e;
  ue::Declarations group("helper");
  const Helper helper(group);
  REQUIRE(Resolve(group).empty());
  REQUIRE(group.Ready());
  CHECK_EQ(helper.DefaultObject().Address(), e.helper_default);
  CHECK_EQ(helper.is_dying.Get().Address(), e.is_dying);
  CHECK_EQ(helper.is_dying.Declared(), "static bool(Object target)");

  e.SetProcessEvent(e.helper_default, &IsDyingEvent);
  OnGameThread([&](ue::GameThread game_thread) {
    CHECK(helper.is_dying.Call(game_thread, ue::Object(0x1000)));
    CHECK_EQ(seen.object, e.helper_default);
    CHECK_EQ(seen.function, e.is_dying);
    CHECK_FALSE(helper.is_dying.Call(game_thread, ue::Object(0x2000)));
  });

  e.SetProcessEvent(e.instance, &AddEvent);
  OnGameThread([&](ue::GameThread game_thread) {
    CHECK_EQ(helper.add.Call(game_thread, ue::Object(e.instance), 2, 3), 5);
    CHECK_EQ(seen.object, e.instance);
  });

  e.SetProcessEvent(e.helper_default, &LogEvent);
  OnGameThread([&](ue::GameThread game_thread) {
    helper.log.Call(game_thread, u"Boss_St02", 4);
    CHECK_EQ(seen.function, e.log);
    CHECK(seen.text == u"Boss_St02");
    int32_t times = 0;
    std::memcpy(&times, std::span(seen.params).subspan(16).data(), 4);
    CHECK_EQ(times, 4);
  });
}

TEST_CASE("a function whose signature isn't the declared one fails") {
  const FunctionEngine e;
  ue::Declarations group("helper");
  struct Wrong : ue::Bind {
    explicit Wrong(ue::Declarations& g) : Bind(g, "CharacterHelper") {}
    ue::StaticFunction<bool(ue::Object victim)> renamed{*this, "IsDying", {"victim"}};
    ue::StaticFunction<bool(int32_t target)> retyped{*this, "IsDying", {"target"}};
    ue::StaticFunction<bool()> fewer{*this, "IsDying", {}};
    ue::StaticFunction<void(ue::Object target)> returns{*this, "IsDying", {"target"}};
    ue::StaticFunction<int32_t(ue::FString text, int32_t times)> no_return{
        *this, "Log", {"Text", "Times"}};
    ue::MemberFunction<bool(ue::Object target)> member{*this, "IsDying", {"target"}};
    ue::StaticFunction<int32_t(int32_t a, int32_t b)> static_add{*this, "Add_IntInt", {"A", "B"}};
    ue::StaticFunction<void()> missing{*this, "IsAlive", {}};
  };
  const Wrong wrong(group);

  const std::vector<std::string> errors = Resolve(group);
  REQUIRE_EQ(errors.size(), 8);
  CHECK_EQ(errors[0], "helper: CharacterHelper:IsDying: parameter 1 is target, declared victim");
  CHECK_EQ(errors[1], "helper: CharacterHelper:IsDying: target is ObjectProperty, declared int32");
  CHECK_EQ(errors[2], "helper: CharacterHelper:IsDying: has 1 parameters (target), declared 0");
  CHECK_EQ(errors[3], "helper: CharacterHelper:IsDying: returns a value, declared void");
  CHECK_EQ(errors[4], "helper: CharacterHelper:Log: returns nothing, declared int32");
  CHECK_EQ(errors[5], "helper: CharacterHelper:IsDying: is static, declared a member function");
  CHECK_EQ(errors[6], "helper: CharacterHelper:Add_IntInt: is a member function, declared static");
  CHECK_EQ(errors[7], "helper: CharacterHelper:IsAlive: no such function");
  CHECK_FALSE(group.Ready());
}

namespace {

// The finder build/ gives: here, the thunk's address plus 0x100.
Result<Address> FindByThunk(std::string_view /*function*/, Address thunk) { return thunk + 0x100; }

}  // namespace

TEST_CASE("a native function's implementation comes from its thunk, through the finder") {
  FunctionEngine e;
  // research/engine.md: Func is a jmp stub to the thunk, which the finder is given.
  const Address code = e.memory.Allocate(32);
  e.memory.Write<uint8_t>(code, 0xE9);
  e.memory.Write<int32_t>(code + 1, 11);  // to code + 16
  e.memory.Write(e.is_dying + FakeEngine::kFunctionNative, code);
  ue::Globals globals = e.fake.Globals();
  globals.find_implementation = &FindByThunk;
  ue::SetGlobals(globals);

  ue::Declarations group("helper");
  const Helper helper(group);
  CHECK_FALSE(helper.is_dying.Implementation());  // not resolved yet
  REQUIRE(Resolve(group).empty());

  CHECK_EQ(helper.is_dying.Implementation(), Result<Address>(code + 16 + 0x100));
  const Result<Address> not_native = helper.log.Implementation();  // its Func is 0
  REQUIRE_FALSE(not_native);
  CHECK_EQ(not_native.error().message, "CharacterHelper:Log isn't a native function");
}

}  // namespace cvap
