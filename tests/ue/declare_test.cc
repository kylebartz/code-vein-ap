// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/declare.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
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

TEST_CASE("a parameterless Blueprint event dispatches the receiver's override") {
  FunctionEngine e;
  // The native event and Blueprint override are separate UFunctions (research/engine.md,
  // "Hooking a member function"). ProcessEvent must get the latter to run the Blueprint.
  e.fake.AddFunction(e.helper, "ReloadProgress", kNative, 0, 0xFFFF, 0);
  const Address blueprint = e.fake.MakeClass("BP_ProgressLoader_C", e.helper);
  const Address overriding_event = e.fake.AddFunction(blueprint, "ReloadProgress", 0, 0, 0xFFFF, 0);
  const Address receiver = e.fake.AddObject("ProgressLoader", blueprint);

  ue::Declarations group("scenario");
  ue::Bind loader(group, "CharacterHelper");
  const ue::MemberFunction<void()> reload(loader, "ReloadProgress", {});
  REQUIRE(Resolve(group).empty());
  e.SetProcessEvent(receiver, [](Address object, Address function, void* /*params*/) {
    seen = {.object = object, .function = function, .params = {}, .text = {}};
  });
  seen = {};

  OnGameThread([&](ue::GameThread game_thread) {
    const Result<bool> native = reload.CallOverride(game_thread, ue::Object(e.instance));
    REQUIRE(native);
    CHECK_FALSE(*native);
    CHECK_EQ(seen.function, 0);
    const Result<bool> dispatched = reload.CallOverride(game_thread, ue::Object(receiver));
    REQUIRE(dispatched);
    CHECK(*dispatched);
    CHECK_EQ(seen.object, receiver);
    CHECK_EQ(seen.function, overriding_event);
  });
}

TEST_CASE("typed interface calls use the current receiver's function") {
  FunctionEngine e;
  const Address native = e.fake.AddFunction(e.helper, "Notify", kNative, 5, 4, 0);
  const Address blueprint = e.fake.MakeClass("BP_Indicator_C", e.fake.ObjectClass());
  const Address override = e.fake.AddFunction(blueprint, "Notify", 0, 9, 8, 0);
  const Address receiver = e.fake.AddObject("Indicator", blueprint);
  // The implementation may have different offsets and locals. Its own signature drives the call.
  e.fake.AddProperty(native, "Count", e.integer, 0, 4, kParm);
  e.fake.AddProperty(override, "Count", e.integer, 4, 4, kParm);
  for (const auto& [function, offset] : {std::pair{native, 4}, std::pair{override, 8}}) {
    const Address result =
        e.fake.AddProperty(function, "ReturnValue", e.boolean, offset, 1, kReturnParm);
    e.memory.Write<uint8_t>(result + FakeEngine::kBoolFieldMask, 0xFF);
  }

  ue::Declarations group("hud");
  ue::Bind interface(group, "CharacterHelper");
  const ue::MemberFunction<bool(int32_t)> notify(interface, "Notify", {"Count"});
  REQUIRE(Resolve(group).empty());

  e.SetProcessEvent(receiver, [](Address object, Address function, void* params) {
    seen = {.object = object, .function = function, .params = {}, .text = {}};
    if (ue::ReadFunctionInfo(ue::Function(function)).parms_size != 9) return;
    const std::span bytes(static_cast<std::byte*>(params), 9);
    int32_t count = 0;
    std::memcpy(&count, bytes.subspan(4).data(), sizeof(count));
    bytes[8] = count == 3 ? std::byte{1} : std::byte{};
  });
  OnGameThread([&](ue::GameThread game_thread) {
    const auto result = notify.CallOnReceiver(game_thread, ue::Object(receiver), 3);
    REQUIRE(result);
    CHECK(*result);
    CHECK_EQ(seen.object, receiver);
    CHECK_EQ(seen.function, override);
    CHECK_EQ(notify.Get().Address(), native);
  });
}

TEST_CASE("typed static calls decode separate ProcessEvent outputs") {
  FunctionEngine e;
  // UIHelper:GetFadeState uses one input, two output slots and a bool return. A fake bool
  // output shares a byte with another bit to exercise the reflected mask.
  constexpr uint64_t kOutParm = kParm | 0x100;
  const Address get_state = e.fake.AddFunction(e.helper, "GetState", kNativeStatic, 14, 13, 0);
  e.fake.AddProperty(get_state, "Target", e.object, 0, 8, kParm);
  e.fake.AddProperty(get_state, "Mode", e.integer, 8, 4, kOutParm);
  const Address active = e.fake.AddProperty(get_state, "Active", e.boolean, 12, 1, kOutParm);
  e.memory.Write<uint8_t>(active + FakeEngine::kBoolFieldMask, 0x04);
  const Address result =
      e.fake.AddProperty(get_state, "ReturnValue", e.boolean, 13, 1, kReturnParm);
  e.memory.Write<uint8_t>(result + FakeEngine::kBoolFieldMask, 0xFF);

  ue::Declarations group("helper");
  ue::Bind helper(group, "CharacterHelper");
  const ue::StaticFunction<bool(ue::Object, ue::Out<int32_t>, ue::Out<bool>)> get(
      helper, "GetState", {"Target", "Mode", "Active"});
  REQUIRE(Resolve(group).empty());
  e.SetProcessEvent(e.helper_default, [](Address object, Address function, void* params) {
    const std::span bytes(static_cast<std::byte*>(params), 14);
    seen = {
        .object = object, .function = function, .params = {bytes.begin(), bytes.end()}, .text = {}};
    const int32_t mode = 35;
    std::memcpy(bytes.subspan(8).data(), &mode, sizeof(mode));
    bytes[12] = std::byte{0x02};
    bytes[13] = std::byte{0x01};
  });

  OnGameThread([&](ue::GameThread game_thread) {
    const auto [ready, mode, is_active] =
        get.CallReading<1, 2>(game_thread, ue::Object(0x1000), {}, {});
    CHECK(ready);
    CHECK_EQ(mode, 35);
    CHECK_FALSE(is_active);
    REQUIRE_EQ(seen.params.size(), 14);
    CHECK(std::ranges::all_of(std::span(seen.params).subspan(8),
                              [](std::byte value) { return value == std::byte{}; }));
    CHECK_EQ(seen.function, get_state);
  });
}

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

// The finder build/ gives: here, the thunk's address plus 0x100, and the vtable it was given.
Address given_vtable = 0;
Result<Address> FindByThunk(std::string_view /*function*/, Address thunk, Address vtable) {
  given_vtable = vtable;
  return thunk + 0x100;
}

}  // namespace

TEST_CASE("a native function's implementation comes from its thunk, through the finder") {
  FunctionEngine e;
  // research/engine.md: Func is a jmp stub to the thunk, which the finder is given.
  const Address code = e.memory.Allocate(32);
  e.memory.Write<uint8_t>(code, 0xE9);
  e.memory.Write<int32_t>(code + 1, 11);  // to code + 16
  e.memory.Write(e.is_dying + FakeEngine::kFunctionNative, code);
  e.memory.Write(e.add + FakeEngine::kFunctionNative, code + 16);
  e.memory.Write(e.helper_default, e.vtable);  // a UObject starts with its vtable pointer
  ue::Globals globals = e.fake.Globals();
  globals.find_implementation = &FindByThunk;
  ue::SetGlobals(globals);

  ue::Declarations group("helper");
  const Helper helper(group);
  CHECK_FALSE(helper.is_dying.Implementation());  // not resolved yet
  REQUIRE(Resolve(group).empty());

  // A static function's thunk is given no vtable; a member function's, its class's default
  // object's (research/engine.md, "Hooking a member function").
  given_vtable = 1;
  CHECK_EQ(helper.is_dying.Implementation(), Result<Address>(code + 16 + 0x100));
  CHECK_EQ(given_vtable, 0);
  CHECK_EQ(helper.add.Implementation(), Result<Address>(code + 16 + 0x100));
  CHECK_EQ(given_vtable, e.vtable);

  const Result<Address> not_native = helper.log.Implementation();  // its Func is 0
  REQUIRE_FALSE(not_native);
  CHECK_EQ(not_native.error().message, "CharacterHelper:Log isn't a native function");
}

}  // namespace cvap

// Enums: declared in C++, checked against the game's by name and value.
namespace cvap::test_enums {
enum class DownType : uint8_t { kNone = 0, kProne = 1, kSupine = 2 };
enum class Missing : uint8_t { kAny = 0 };
}  // namespace cvap::test_enums

template <>
struct cvap::ue::GameEnum<cvap::test_enums::DownType> {
  static constexpr std::string_view kName = "ECharacterDownType";
  static constexpr std::array<EnumValueName<test_enums::DownType>, 3> kValues = {
      {{test_enums::DownType::kNone, "None"},
       {test_enums::DownType::kProne, "Prone"},
       {test_enums::DownType::kSupine, "Supine"}}};
};
template <>
struct cvap::ue::GameEnum<cvap::test_enums::Missing> {
  static constexpr std::string_view kName = "ENoSuchEnum";
  static constexpr std::array<EnumValueName<test_enums::Missing>, 1> kValues = {
      {{test_enums::Missing::kAny, "Any"}}};
};

namespace cvap {

namespace {

using test_enums::DownType;

// research/engine.md, "Enums": CharacterHelper:TryExecuteDeath's DownType, an EnumProperty of
// ECharacterDownType (UnderlyingProp a 1-byte ByteProperty at 0x70, the UEnum at 0x78), its
// names stored "ECharacterDownType::Prone"; a TEnumAsByte field (a ByteProperty with the UEnum at
// 0x70); and the wrong cases: an int, a plain byte, another enum, a 4-byte underlying property.
struct EnumEngine {
  test::FakeMemory memory;
  FakeEngine fake{memory};
  Address byte = fake.PropertyClass("ByteProperty");
  Address integer = fake.PropertyClass("IntProperty");
  Address enum_property = fake.PropertyClass("EnumProperty");
  Address down_type = fake.MakeEnum("ECharacterDownType", kDownTypeValues);
  Address other = fake.MakeEnum("EOtherType", kOtherValues);
  Address helper = fake.MakeClass("CharacterHelper", fake.ObjectClass(), 0x40);
  Address helper_default =
      fake.AddObject("Default__CharacterHelper", helper, 0, FakeEngine::kRfClassDefaultObject);
  Address try_death = fake.AddFunction(helper, "TryExecuteDeath", kNativeStatic, 3, 2, 0);
  Address vtable = memory.Allocate(std::size_t{0x40} * 8);

  static constexpr std::array<std::pair<std::string_view, int64_t>, 4> kDownTypeValues = {{
      {"ECharacterDownType::None", 0},
      {"ECharacterDownType::Prone", 1},
      {"ECharacterDownType::Supine", 2},
      {"ECharacterDownType::ECharacterDownType_MAX", 3},
  }};
  static constexpr std::array<std::pair<std::string_view, int64_t>, 1> kOtherValues = {
      {{"EOtherType::None", 0}}};

  EnumEngine() {
    ue::SetGlobals(fake.Globals());
    AddEnumProperty(helper, "DownType", 0x28, down_type, byte, 1);
    const Address as_byte = fake.AddProperty(helper, "LastDownType", byte, 0x29, 1);
    memory.Write(as_byte + FakeEngine::kPropertyInner, down_type);
    fake.AddProperty(helper, "Count", integer, 0x2C, 4);
    fake.AddProperty(helper, "PlainByte", byte, 0x30, 1);
    AddEnumProperty(helper, "OtherType", 0x31, other, byte, 1);
    AddEnumProperty(helper, "WideType", 0x34, down_type, integer, 4);
    fake.AddProperty(helper, "NoEnum", enum_property, 0x38, 1);  // no underlying property, no enum
    AddEnumProperty(try_death, "DownType", 0, down_type, byte, 1, kParm);
    AddEnumProperty(try_death, "IsForce", 1, down_type, byte, 1, kParm);  // an enum, for the test
    AddEnumProperty(try_death, "ReturnValue", 2, down_type, byte, 1, kReturnParm);
  }

  Address AddEnumProperty(Address owner, std::string_view name, int32_t offset, Address enumeration,
                          Address underlying_type, int32_t size, uint64_t flags = 0) {
    const Address property = fake.AddProperty(owner, name, enum_property, offset, size, flags);
    const Address underlying =
        fake.AddInnerProperty(property, "UnderlyingType", underlying_type, 0, size);
    memory.Write(property + FakeEngine::kPropertyInner, underlying);
    memory.Write(property + FakeEngine::kEnumPropertyEnum, enumeration);
    return property;
  }
};

struct EnumHelper : ue::Bind {
  explicit EnumHelper(ue::Declarations& group) : Bind(group, "CharacterHelper") {}
  ue::Field<DownType> down_type{*this, "DownType"};
  ue::Field<DownType> last_down_type{*this, "LastDownType"};
  ue::StaticFunction<DownType(DownType down_type, DownType is_force)> try_death{
      *this, "TryExecuteDeath", {"DownType", "IsForce"}};
};

// TryExecuteDeath: returns the larger of its two arguments.
void TryDeathEvent(Address object, Address function, void* params) {
  const std::span bytes(static_cast<std::byte*>(params), 3);
  seen = {
      .object = object, .function = function, .params = {bytes.begin(), bytes.end()}, .text = {}};
  bytes[2] = std::max(bytes[0], bytes[1]);
}

}  // namespace

TEST_CASE("type discovery skips loading classes and starts fresh on each resolve") {
  test::FakeMemory memory;
  FakeEngine fake(memory);
  ue::SetGlobals(fake.Globals());
  const Address loading = fake.MakeClass("Helper", fake.ObjectClass());
  memory.Write(loading + FakeEngine::kObjectFlags, FakeEngine::kRfNeedLoad);
  const Address ready = fake.MakeClass("Helper", fake.ObjectClass());
  fake.AddObject("Unrelated", ready);

  ue::Declarations group("loading");
  ue::Bind helper(group, "Helper");
  std::array groups = {&group};
  OnGameThread([&](ue::GameThread thread) {
    const auto first = ue::Resolve(thread, groups);
    REQUIRE(first.errors.empty());
    CHECK_EQ(helper.Type().Address(), ready);
    // The loading class is skipped, so the visited count excludes one slot.
    CHECK_EQ(first.objects, ue::ObjectIndex(ue::Object(ready)));

    memory.Write<int32_t>(loading + FakeEngine::kObjectFlags, 0);
    const auto second = ue::Resolve(thread, groups);
    REQUIRE(second.errors.empty());
    CHECK_EQ(helper.Type().Address(), loading);
    CHECK_EQ(second.objects, ue::ObjectIndex(ue::Object(loading)) + 1);
  });
}

TEST_CASE("type discovery without any requests does not walk the object array") {
  test::FakeMemory memory;
  const FakeEngine fake(memory);
  ue::SetGlobals(fake.Globals());
  ue::Declarations group("empty");
  std::array groups = {&group};
  OnGameThread([&](ue::GameThread thread) {
    const auto before = ue::ObjectWalks();
    CHECK(ue::Resolve(thread, groups).errors.empty());
    CHECK_EQ(ue::ObjectWalks(), before);
    CHECK(group.Ready());
  });
}

TEST_CASE("type discovery stops at the last requested type across groups") {
  EnumEngine e;
  ue::Declarations first("first");
  ue::Declarations second("second");
  EnumHelper helper(first);
  EnumHelper shared(second);
  ue::Bind data(second, "CharacterHelper", ue::Bind::Kind::kStruct);
  std::array groups = {&first, &second};

  // Duplicate class and enum names cannot satisfy the missing same-named struct.
  e.fake.MakeClass("CharacterHelper", e.fake.ObjectClass());
  e.fake.MakeEnum("ECharacterDownType", EnumEngine::kDownTypeValues);
  const Address tail = e.fake.AddObject("Tail", e.helper);
  OnGameThread([&](ue::GameThread thread) {
    const auto missing = ue::Resolve(thread, groups);
    CHECK_EQ(missing.objects, ue::ObjectIndex(ue::Object(tail)) + 1);
    REQUIRE_EQ(missing.errors.size(), 1);
    CHECK(first.Ready());
    CHECK_FALSE(second.Ready());
  });

  const Address last = e.fake.MakeStruct("CharacterHelper", 0x30);
  e.fake.AddObject("Unrelated", e.helper);
  OnGameThread([&](ue::GameThread thread) {
    const auto found = ue::Resolve(thread, groups);
    CHECK_EQ(found.objects, ue::ObjectIndex(ue::Object(last)) + 1);
    REQUIRE(found.errors.empty());
    CHECK_EQ(data.Type().Address(), last);
    CHECK_EQ(helper.Type().Address(), e.helper);
    CHECK_EQ(shared.Type().Address(), e.helper);
    CHECK_EQ(second.Enums()[0].found.Address(), e.down_type);
  });
}

TEST_CASE("type discovery waits for a late enum but checks members beyond it") {
  test::FakeMemory memory;
  FakeEngine fake(memory);
  ue::SetGlobals(fake.Globals());
  const Address helper = fake.MakeClass("Helper", fake.ObjectClass(), 0x40);
  const Address byte = fake.PropertyClass("ByteProperty");
  const Address last = fake.MakeEnum("ECharacterDownType", EnumEngine::kDownTypeValues);
  const Address property = fake.AddProperty(helper, "State", byte, 0x28, 1);
  memory.Write(property + FakeEngine::kPropertyInner, last);

  ue::Declarations group("late");
  ue::Bind owner(group, "Helper");
  ue::Field<DownType> state(owner, "State");
  std::array groups = {&group};
  OnGameThread([&](ue::GameThread thread) {
    const auto found = ue::Resolve(thread, groups);
    CHECK_EQ(found.objects, ue::ObjectIndex(ue::Object(last)) + 1);
    REQUIRE(found.errors.empty());
    CHECK_EQ(group.Enums()[0].found.Address(), last);
    CHECK_EQ(state.Found().Address(), property);
    CHECK(group.Ready());
  });
}

TEST_CASE("an enum field and parameter resolve, read and pass their values") {
  EnumEngine e;
  ue::Declarations group("helper");
  const EnumHelper helper(group);
  REQUIRE(group.Enums().size() == 1);  // one entry, however many members use it
  CHECK_EQ(Resolve(group), std::vector<std::string>{});
  REQUIRE(group.Ready());
  CHECK_EQ(group.Enums()[0].found.Address(), e.down_type);
  CHECK(group.Enums()[0].problems.empty());
  CHECK_EQ(helper.down_type.Declared(), "ECharacterDownType");

  const Address instance = e.fake.AddObject("CharacterHelper_0", e.helper);
  e.memory.Write<uint8_t>(instance + 0x28, 2);
  e.memory.Write<uint8_t>(instance + 0x29, 1);
  CHECK(helper.down_type.Read(ue::Object(instance)) == DownType::kSupine);
  CHECK(helper.last_down_type.Read(ue::Object(instance)) == DownType::kProne);

  e.memory.Write(
      e.vtable + (Address{0x3F} * 8),
      // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- as the game has it
      reinterpret_cast<Address>(&TryDeathEvent));
  e.memory.Write(e.helper_default, e.vtable);
  OnGameThread([&](ue::GameThread game_thread) {
    CHECK(helper.try_death.Call(game_thread, DownType::kProne, DownType::kSupine) ==
          DownType::kSupine);
    REQUIRE_EQ(seen.params.size(), 3);
    CHECK_EQ(seen.params[0], std::byte{1});
    CHECK_EQ(seen.params[1], std::byte{2});
  });
}

TEST_CASE("an enum whose values differ fails once per difference") {
  test::FakeMemory memory;
  FakeEngine fake(memory);
  ue::SetGlobals(fake.Globals());
  // Names stored without the prefix (a regular enum), Supine at 3, no Prone.
  constexpr std::array<std::pair<std::string_view, int64_t>, 2> kValues = {
      {{"None", 0}, {"Supine", 3}}};
  const Address down_type = fake.MakeEnum("ECharacterDownType", kValues);
  const Address helper = fake.MakeClass("CharacterHelper", fake.ObjectClass(), 0x40);
  const Address byte = fake.PropertyClass("ByteProperty");
  const Address as_byte = fake.AddProperty(helper, "LastDownType", byte, 0x29, 1);
  memory.Write(as_byte + FakeEngine::kPropertyInner, down_type);
  ue::Declarations group("helper");
  struct Uses : ue::Bind {
    explicit Uses(ue::Declarations& g) : Bind(g, "CharacterHelper") {}
    ue::Field<DownType> last_down_type{*this, "LastDownType"};
  };
  const Uses uses(group);

  const std::vector<std::string> errors = Resolve(group);
  REQUIRE_EQ(errors.size(), 2);
  CHECK_EQ(errors[0], "helper: ECharacterDownType::Prone: no such value");
  CHECK_EQ(errors[1], "helper: ECharacterDownType::Supine: is 3, declared 2");
  CHECK_EQ(
      group.Enums()[0].problems,
      "ECharacterDownType::Prone: no such value; ECharacterDownType::Supine: is 3, declared 2");
  const Result<void> ready = group.Ready();
  REQUIRE_FALSE(ready);
  CHECK_EQ(ready.error().message, "helper: 2 declarations didn't resolve (see the log)");
}

TEST_CASE("an enum property of another kind, enum or size, or a missing enum, fails") {
  const EnumEngine e;
  ue::Declarations group("helper");
  struct Wrong : ue::Bind {
    explicit Wrong(ue::Declarations& g) : Bind(g, "CharacterHelper") {}
    ue::Field<DownType> count{*this, "Count"};
    ue::Field<DownType> plain_byte{*this, "PlainByte"};
    ue::Field<DownType> other_type{*this, "OtherType"};
    ue::Field<DownType> wide_type{*this, "WideType"};
    ue::Field<DownType> no_enum{*this, "NoEnum"};
    ue::Field<test_enums::Missing> missing{*this, "DownType"};
  };
  const Wrong wrong(group);

  const std::vector<std::string> errors = Resolve(group);
  REQUIRE_EQ(errors.size(), 7);
  CHECK_EQ(errors[0],
           "helper: CharacterHelper.Count: is IntProperty, declared the enum ECharacterDownType");
  CHECK_EQ(errors[1],
           "helper: CharacterHelper.PlainByte: is a ByteProperty of no enum, declared "
           "ECharacterDownType");
  CHECK_EQ(
      errors[2],
      "helper: CharacterHelper.OtherType: is the enum EOtherType, declared ECharacterDownType");
  CHECK_EQ(errors[3],
           "helper: CharacterHelper.WideType: is 4 bytes, declared ECharacterDownType (1 bytes)");
  CHECK_EQ(errors[4],
           "helper: CharacterHelper.NoEnum: is an EnumProperty of no enum, declared "
           "ECharacterDownType");
  CHECK_EQ(
      errors[5],
      "helper: CharacterHelper.DownType: is the enum ECharacterDownType, declared ENoSuchEnum");
  CHECK_EQ(errors[6], "helper: ENoSuchEnum: no enum of that name");
  CHECK_FALSE(group.Ready());
}

}  // namespace cvap

namespace cvap {

TEST_CASE("a function's enum parameters are checked like a field's") {
  const EnumEngine e;
  ue::Declarations group("helper");
  struct OnlyFunction : ue::Bind {
    explicit OnlyFunction(ue::Declarations& g) : Bind(g, "CharacterHelper") {}
    ue::StaticFunction<void(test_enums::Missing down_type)> try_death{
        *this, "TryExecuteDeath", {"DownType"}};
  };
  const OnlyFunction only(group);
  REQUIRE_EQ(group.Enums().size(), 1);
  const std::vector<std::string> errors = Resolve(group);
  REQUIRE_FALSE(errors.empty());
  CHECK_EQ(errors.back(), "helper: ENoSuchEnum: no enum of that name");
}

namespace {

// The struct types of the value-passing test: one passed as another object's bytes, one filled
// in by the caller, and one of the wrong size.
struct FontInfo {
  static constexpr std::string_view kName = "SlateFontInfo";
};
struct Layout {
  static constexpr std::string_view kName = "AnchorData";
  std::array<float, 10> values{};
};
struct ShortLayout {
  static constexpr std::string_view kName = "AnchorData";
  float value = 0;
};

constexpr std::size_t kFontSize = 0x58;
constexpr std::size_t kLayoutSize = 0x28;
constexpr std::size_t kTextSize = 0x18;
constexpr std::byte kGameText{0x5A};

Address make_text_function = 0;

// MakeText writes the game's text into its return value; the others keep their parameters.
void ValueEvent(Address object, Address function, void* params) {
  const auto size =
      static_cast<std::size_t>(ue::ReadFunctionInfo(ue::Function(function)).parms_size);
  const std::span bytes(static_cast<std::byte*>(params), size);
  seen = {.object = object, .function = function, .params = {}, .text = {}};
  if (function == make_text_function) {
    std::ranges::fill(bytes.subspan(16), kGameText);
    return;
  }
  seen.params.assign(bytes.begin(), bytes.end());
}

struct ValueEngine : FunctionEngine {
  Address structure = fake.PropertyClass("StructProperty");
  Address text = fake.PropertyClass("TextProperty");
  Address font = fake.MakeStruct("SlateFontInfo", kFontSize);
  Address layout = fake.MakeStruct("AnchorData", kLayoutSize);
  Address make_text = fake.AddFunction(helper, "MakeText", kNativeStatic, 16 + kTextSize, 16, 0);
  Address use_text = fake.AddFunction(helper, "UseText", kNativeStatic, kTextSize, 0xFFFF, 0);
  Address set_font = fake.AddFunction(helper, "SetFont", kNativeStatic, kFontSize, 0xFFFF, 0);
  Address set_layout = fake.AddFunction(helper, "SetLayout", kNativeStatic, kLayoutSize, 0xFFFF, 0);

  ValueEngine() {
    fake.AddProperty(make_text, "inString", str, 0, 16, kParm);
    fake.AddProperty(make_text, "ReturnValue", text, 16, kTextSize, kReturnParm);
    fake.AddProperty(use_text, "InText", text, 0, kTextSize, kParm);
    const Address font_parameter =
        fake.AddProperty(set_font, "InFontInfo", structure, 0, kFontSize, kParm);
    memory.Write(font_parameter + FakeEngine::kPropertyInner, font);
    const Address layout_parameter =
        fake.AddProperty(set_layout, "InLayoutData", structure, 0, kLayoutSize, kParm);
    memory.Write(layout_parameter + FakeEngine::kPropertyInner, layout);
    make_text_function = make_text;
    SetProcessEvent(helper_default, &ValueEvent);
  }
};

}  // namespace

TEST_CASE("text and struct values pass through ProcessEvent as the game's bytes") {
  ValueEngine e;
  ue::Declarations group("values");
  struct Values : ue::Bind {
    explicit Values(ue::Declarations& g) : Bind(g, "CharacterHelper") {}
    ue::StaticFunction<ue::FText(ue::FString)> make_text{*this, "MakeText", {"inString"}};
    ue::StaticFunction<void(ue::FText)> use_text{*this, "UseText", {"InText"}};
    ue::StaticFunction<void(ue::StructRef<FontInfo>)> set_font{*this, "SetFont", {"InFontInfo"}};
    ue::StaticFunction<void(Layout)> set_layout{*this, "SetLayout", {"InLayoutData"}};
  } values(group);
  REQUIRE(Resolve(group).empty());

  // Another object's font, as its field holds it.
  const Address source = e.memory.Allocate(kFontSize);
  for (std::size_t i = 0; i < kFontSize; ++i) {
    e.memory.Write<uint8_t>(source + i, static_cast<uint8_t>(i + 1));
  }
  Layout layout;
  float next = 1.0F;
  for (float& value : layout.values) {
    value = next++;
  }

  OnGameThread([&](ue::GameThread game_thread) {
    const ue::FText made = values.make_text.Call(game_thread, u"Archipelago");
    CHECK(std::ranges::all_of(made.Bytes(), [](std::byte b) { return b == kGameText; }));

    values.use_text.Call(game_thread, made);
    CHECK(std::ranges::equal(seen.params, made.Bytes()));

    values.set_font.Call(game_thread, ue::StructRef<FontInfo>(source));
    REQUIRE_EQ(seen.params.size(), kFontSize);
    CHECK(std::ranges::equal(seen.params, memory::View(source, kFontSize)));

    values.set_layout.Call(game_thread, layout);
    REQUIRE_EQ(seen.params.size(), kLayoutSize);
    CHECK(std::ranges::equal(seen.params, std::as_bytes(std::span(layout.values))));
  });
}

namespace {

// FVector as Actor:K2_GetActorLocation returns it and SceneComponent:RelativeLocation holds it
// (UE 4.18: three floats, 12 bytes).
struct Location {
  static constexpr std::string_view kName = "Vector";
  float x = 0;
  float y = 0;
  float z = 0;
};

constexpr std::array<float, 3> kGameLocation = {-15898.5F, -3923.0F, 38304.25F};

}  // namespace

TEST_CASE("a plain struct is read as a return value and as a field, as the game's bytes") {
  FunctionEngine e;
  const Address structure = e.fake.PropertyClass("StructProperty");
  const Address vector = e.fake.MakeStruct("Vector", 12);
  const Address get = e.fake.AddFunction(e.helper, "K2_GetActorLocation", kNative, 12, 0, 0);
  const Address returned = e.fake.AddProperty(get, "ReturnValue", structure, 0, 12, kReturnParm);
  e.memory.Write(returned + FakeEngine::kPropertyInner, vector);
  const Address field = e.fake.AddProperty(e.helper, "RelativeLocation", structure, 0x28, 12);
  e.memory.Write(field + FakeEngine::kPropertyInner, vector);
  e.SetProcessEvent(e.instance, [](Address /*object*/, Address /*function*/, void* params) {
    std::memcpy(params, kGameLocation.data(), sizeof(kGameLocation));
  });

  ue::Declarations group("locations");
  struct Locations : ue::Bind {
    explicit Locations(ue::Declarations& g) : Bind(g, "CharacterHelper") {}
    ue::MemberFunction<Location()> get{*this, "K2_GetActorLocation", {}};
    ue::Field<Location> relative{*this, "RelativeLocation"};
  } locations(group);
  REQUIRE(Resolve(group).empty());

  // A holder of the bound class, laid out as reflection says (the field at 0x28).
  const Address holder = e.memory.Allocate(0x40);
  const Address held = holder + 0x28;
  e.memory.Write(held, 1.5F);
  e.memory.Write(held + 4, -2.5F);
  e.memory.Write(held + 8, 3.25F);

  OnGameThread([&](ue::GameThread game_thread) {
    const Location got = locations.get.Call(game_thread, ue::Object(e.instance));
    CHECK_EQ(got.x, kGameLocation[0]);
    CHECK_EQ(got.y, kGameLocation[1]);
    CHECK_EQ(got.z, kGameLocation[2]);
  });
  const Location read = locations.relative.Read(ue::Object(holder));
  CHECK_EQ(read.x, 1.5F);
  CHECK_EQ(read.y, -2.5F);
  CHECK_EQ(read.z, 3.25F);
}

TEST_CASE("a plain struct of another size than the game's fails") {
  const ValueEngine e;
  ue::Declarations group("values");
  const struct Wrong : ue::Bind {
    explicit Wrong(ue::Declarations& g) : Bind(g, "CharacterHelper") {}
    ue::StaticFunction<void(ShortLayout)> set_layout{*this, "SetLayout", {"InLayoutData"}};
  } wrong(group);
  CHECK_EQ(Resolve(group),
           std::vector<std::string>{"values: CharacterHelper:SetLayout: InLayoutData is 40 bytes, "
                                    "declared 4"});
}

namespace {

// AppFieldManager:GetCurrentField's shape: a void function that fills a 16-byte struct.
struct MetaInfo {
  static constexpr std::string_view kName = "FieldMetaInfo";
  std::array<std::byte, 0x10> bytes{};
};
constexpr std::size_t kMetaSize = 0x10;
constexpr std::byte kMetaByte{0xA7};

void FillMetaEvent(Address /*object*/, Address /*function*/, void* params) {
  std::ranges::fill(std::span(static_cast<std::byte*>(params), 8 + kMetaSize).subspan(8),
                    kMetaByte);
}

}  // namespace

TEST_CASE("a void call returns its plain struct out parameter as the game filled it") {
  FunctionEngine e;
  constexpr uint64_t kOutParm = kParm | 0x100;
  const Address structure = e.fake.PropertyClass("StructProperty");
  const Address meta = e.fake.MakeStruct("FieldMetaInfo", kMetaSize);
  const Address get_field =
      e.fake.AddFunction(e.helper, "GetCurrentField", kNativeStatic, 8 + kMetaSize, 0xFFFF, 0);
  e.fake.AddProperty(get_field, "WorldContextObject", e.object, 0, 8, kParm);
  const Address out =
      e.fake.AddProperty(get_field, "OutMetaInfo", structure, 8, kMetaSize, kOutParm);
  e.memory.Write(out + FakeEngine::kPropertyInner, meta);

  ue::Declarations group("fields");
  ue::Bind helper(group, "CharacterHelper");
  const ue::StaticFunction<void(ue::Object, ue::Out<MetaInfo>)> current(
      helper, "GetCurrentField", {"WorldContextObject", "OutMetaInfo"});
  REQUIRE(Resolve(group).empty());
  e.SetProcessEvent(e.helper_default, &FillMetaEvent);

  OnGameThread([&](ue::GameThread game_thread) {
    const auto [info] = current.CallReading<1>(game_thread, ue::Object(0x1000), {});
    CHECK(std::ranges::all_of(info.bytes, [](std::byte b) { return b == kMetaByte; }));
  });
}

}  // namespace cvap
