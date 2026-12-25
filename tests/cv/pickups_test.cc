// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include <array>
#include <bit>
#include <cstdint>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "doctest/doctest.h"

#include "base/error.h"
#include "base/memory.h"
#include "cv/cv.h"
#include "cv/events.h"
#include "cv/fake_game_thread.h"
#include "cv/flag_copy.h"
#include "cv/flow.h"
#include "support/fake_host.h"
#include "support/fake_memory.h"
#include "ue/fake_engine.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {
enum class FieldTriggerInputType : uint8_t;
enum class FieldTriggerBindingState : uint8_t;
}  // namespace cvap::cv

namespace cvap {
namespace {

using cv::FieldTriggerBindingState;
using cv::FieldTriggerInputType;
using memory::Address;
using test::FakeEngine;

constexpr uint64_t kParm = 0x80;
constexpr uint64_t kReturnParm = 0x480;
constexpr uint32_t kNative = 0x400;

// Native member ABI from research/pickups.md. The fixture supplies bGetItem on success, as the
// vanilla pickup does by the end of the gain tick.
FieldTriggerBindingState Input(void* /*actor*/, FieldTriggerInputType /*input*/,
                               void* /*character*/, bool /*bound*/) {
  return FieldTriggerBindingState{0};
}
void Hold(void* /*component*/, const void* /*name*/, bool /*value*/, bool /*persistent*/) {}
void Gain(void* /*component*/, void* /*article*/, int32_t /*count*/) {}

Result<Address> Implementation(std::string_view name, Address /*thunk*/, Address /*vtable*/) {
  if (name == "FieldTriggerItemBase:ProcessInputButtonEvent") return std::bit_cast<Address>(&Input);
  if (name == "HoldStateComponent:SetBooldata") return std::bit_cast<Address>(&Hold);
  if (name == "ItemComponent:RPCServer_GainItem") return std::bit_cast<Address>(&Gain);
  return Fail("no pattern");
}

template <typename Fn>
Fn Detour(Fn original) {
  for (const auto& hook : test::Hooks()) {
    if (memory::AddressOf(hook.target) == std::bit_cast<Address>(original)) {
      return memory::Function<Fn>(memory::AddressOf(hook.detour));
    }
  }
  FAIL("no hook on the fake implementation");
  return nullptr;
}

struct PickupEngine {
  test::FakeMemory memory;
  FakeEngine fake{memory};
  Address thunk = memory.Allocate(16);
  Address article_class = fake.MakeClass("ArticleBase", fake.ObjectClass(), 0x60);
  Address trigger_class = fake.MakeClass("FieldTriggerBase", fake.ObjectClass(), 0x400);
  Address item_class = fake.MakeClass("FieldTriggerItemBase", trigger_class, 0x6A8);
  Address hold_class = fake.MakeClass("HoldStateComponent", fake.ObjectClass());
  Address component_class = fake.MakeClass("ItemComponent", fake.ObjectClass());
  Address actor_class = fake.MakeClass("Actor", fake.ObjectClass());
  Address package = fake.AddObject("/Game/Maps/St02_Underpass_GameBP", fake.PackageClass());
  Address world = fake.AddObject("St02_Underpass_GameBP", fake.ObjectClass(), package);
  Address level = fake.AddObject("PersistentLevel", fake.ObjectClass(), world);
  Address trigger = fake.AddObject("FieldTrigger_Item_C11_12", item_class, level);
  Address other_trigger = fake.AddObject("FieldTrigger_Item_C12", item_class, level);
  Address hold = fake.AddObject("HoldState", hold_class, trigger);
  Address other_hold = fake.AddObject("HoldState", hold_class, other_trigger);
  Address article = fake.AddObject("DA_Item_Expendables_NonEssential_9", article_class);
  Address player = fake.AddObject("BP_Player_C_0", actor_class, level);
  Address component = fake.AddObject("Item", component_class, player);
  Address bool_type = fake.PropertyClass("BoolProperty");
  Address object_type = fake.PropertyClass("ObjectProperty");
  Address string_type = fake.PropertyClass("StrProperty");
  Address int_type = fake.PropertyClass("IntProperty");

  PickupEngine() {
    memory.Write<uint8_t>(thunk, 0xC3);
    for (const auto cls : {item_class, hold_class, component_class}) {
      fake.AddObject("Default", cls, 0, FakeEngine::kRfClassDefaultObject);
    }
    AddTriggerProperties();
    AddFunctions();
    AddFlow();
    SetString(article + 0x50, u"IAF_Expendables_NonEssential_9");
    for (const auto actor : {trigger, other_trigger}) {
      SetString(actor + 0x30, u"State");
      memory.Write(actor + 0x48, article);
      memory.Write(actor + 0x54, int32_t{1});
      memory.Write(actor + 0x41, uint8_t{1});
    }
    memory.Write(trigger + 0x28, hold);
    memory.Write(other_trigger + 0x28, other_hold);
    ue::Globals globals = fake.Globals();
    globals.find_implementation = &Implementation;
    ue::SetGlobals(globals);
    test::UseFakeHost();
    test::AcceptHooks();
    test::SetTick(100);
    test::OnGameThread([](ue::GameThread game_thread) {
      REQUIRE(cv::OnFirstTick(game_thread));
      cv::Emit(game_thread, {.tick = 100, .data = cv::SaveLoaded{.via = {}}});
    });
    test::RunJobs();
  }

  PickupEngine(const PickupEngine&) = delete;
  PickupEngine& operator=(const PickupEngine&) = delete;
  PickupEngine(PickupEngine&&) = delete;
  PickupEngine& operator=(PickupEngine&&) = delete;

  ~PickupEngine() { cv::Stop(); }

  void AddFlow() {
    const Address engine = fake.MakeClass("GameEngine", fake.ObjectClass(), 0x38);
    const Address instance = fake.MakeClass("AppGameInstance", fake.ObjectClass(), 0x38);
    const Address flow = fake.MakeClass("AppFlowManager", fake.ObjectClass(), 0x38);
    fake.AddProperty(engine, "GameInstance", object_type, 0x28, 8);
    fake.AddProperty(instance, "FlowManager", object_type, 0x28, 8);
    fake.AddProperty(flow, "CurrentFlowState", fake.PropertyClass("NameProperty"), 0x28, 8);
    fake.AddProperty(flow, "ActiveTransition", object_type, 0x30, 8);
  }

  void AddTriggerProperties() {
    // Reflection supplies offsets from the compact fake objects. Enum values are from the SDK.
    constexpr std::array<std::pair<std::string_view, int64_t>, 13> kBuilds = {{
        {"None", 0},
        {"LightWeight", 1},
        {"HeavyWeight", 2},
        {"Sharpen", 3},
        {"KetsugiSpecialization", 4},
        {"SuckSpecialization", 5},
        {"ElementalFireProperty", 6},
        {"ElementalIceProperty", 7},
        {"ElementalThunderProperty", 8},
        {"VenomStatusAilmentProperty", 9},
        {"StunStatusAilmentProperty", 10},
        {"VanishStatusAilmentProperty", 11},
        {"SlowStatusAilmentProperty", 12},
    }};
    EnumProperty(item_class, "DegenerationType", 0x50,
                 fake.MakeEnum("EArmamentDegenerationBuildType", kBuilds), 0);
    fake.AddProperty(item_class, "HoldStateFlagName", string_type, 0x30, 16);
    BoolProperty(item_class, "bIsHoldStateExec", 0x41, 0);
    fake.AddProperty(item_class, "ItemArticle", object_type, 0x48, 8);
    fake.AddProperty(item_class, "ItemCount", int_type, 0x54, 4);
    BoolProperty(item_class, "bGetItem", 0x58, 0);
    fake.AddProperty(trigger_class, "HoldState", object_type, 0x28, 8);
    fake.AddProperty(article_class, "ArticleFlagSymbol", string_type, 0x50, 16);
  }

  void AddFunctions() {
    constexpr std::array<std::pair<std::string_view, int64_t>, 4> kInputs = {{
        {"PressDecide", 0},
        {"ReleaseDecide", 1},
        {"PressCancel", 2},
        {"Force", 4},
    }};
    constexpr std::array<std::pair<std::string_view, int64_t>, 1> kStates = {{{"Update", 0}}};
    const Address press =
        fake.AddFunction(trigger_class, "ProcessInputButtonEvent", kNative, 18, 17, thunk);
    EnumProperty(press, "InputType", 0, fake.MakeEnum("EFieldTriggerInputType", kInputs), kParm);
    fake.AddProperty(press, "Inputter", object_type, 8, 8, kParm);
    BoolProperty(press, "bBoundTrigger", 16, kParm);
    EnumProperty(press, "ReturnValue", 17, fake.MakeEnum("EFieldTriggerBindingState", kStates),
                 kReturnParm);
    const Address set = fake.AddFunction(hold_class, "SetBooldata", kNative, 18, 0xFFFF, thunk);
    fake.AddProperty(set, "Name", string_type, 0, 16, kParm);
    BoolProperty(set, "bFlag", 16, kParm);
    BoolProperty(set, "bIsPersistent", 17, kParm);
    const Address owner = fake.AddFunction(hold_class, "GetOwner", kNative, 8, 0, thunk);
    fake.AddProperty(owner, "ReturnValue", object_type, 0, 8, kReturnParm);
    const Address gain =
        fake.AddFunction(component_class, "RPCServer_GainItem", kNative, 12, 0xFFFF, thunk);
    fake.AddProperty(gain, "ItemArticle", object_type, 0, 8, kParm);
    fake.AddProperty(gain, "ItemCount", int_type, 8, 4, kParm);
    const Address get = fake.AddFunction(actor_class, "GetComponentByClass", kNative, 16, 8, thunk);
    fake.AddProperty(get, "ComponentClass", fake.PropertyClass("ClassProperty"), 0, 8, kParm);
    fake.AddProperty(get, "ReturnValue", object_type, 8, 8, kReturnParm);
  }

  void EnumProperty(Address owner, std::string_view name, int offset, Address enumeration,
                    uint64_t flags) {
    const Address byte = fake.PropertyClass("ByteProperty");
    const Address property = fake.AddProperty(owner, name, byte, offset, 1, flags);
    memory.Write(property + FakeEngine::kPropertyInner, enumeration);
  }

  void BoolProperty(Address owner, std::string_view name, int offset, uint64_t flags) {
    const Address property = fake.AddProperty(owner, name, bool_type, offset, 1, flags);
    memory.Write<uint8_t>(property + FakeEngine::kBoolFieldMask, 0xFF);
  }

  void SetString(Address at, std::u16string_view text) {
    const Address chars = memory.Allocate((text.size() + 1) * sizeof(char16_t));
    memory.WriteU16string(chars, text);
    memory.Write(at, chars);
    memory.Write(at + 8, static_cast<int32_t>(text.size() + 1));
  }

  void Release(Address actor) const {
    const auto detour = Detour(&Input);
    detour(memory::Pointer(actor), FieldTriggerInputType{1}, memory::Pointer(player), false);
  }
  void Give(Address actor) {
    const auto detour = Detour(&Gain);
    detour(memory::Pointer(component), memory::Pointer(article), 1);
    memory.Write(actor + 0x58, uint8_t{1});
  }
  void Save(Address trigger_hold, std::u16string_view key) {
    // The game's native setter receives the pickup's own FString by reference.
    const auto owner = ue::Outer(ue::Object(trigger_hold));
    const Address name = key == u"State" ? owner.Address() + 0x30 : memory.Allocate(16);
    if (key != u"State") SetString(name, key);
    const auto detour = Detour(&Hold);
    detour(memory::Pointer(trigger_hold), memory::Pointer(name), true, true);
  }
};

std::vector<cv::Event>& Received() {
  static std::vector<cv::Event> received;
  return received;
}

void Receive(ue::GameThread /*game_thread*/, const cv::Event& event) {
  if (std::holds_alternative<cv::LocationTaken>(event.data)) Received().push_back(event);
}

struct Journal {
  Journal() {
    Received().clear();
    cv::Subscribe(&Receive);
  }
  Journal(const Journal&) = delete;
  Journal& operator=(const Journal&) = delete;
  Journal(Journal&&) = delete;
  Journal& operator=(Journal&&) = delete;

  ~Journal() { cv::Unsubscribe(&Receive); }
};

void Tick(uint64_t tick) {
  test::SetTick(tick);
  test::OnGameThread(cv::OnEveryTick);
  test::RunJobs();
}

void Flag(uint64_t tick, const char* name = "IAF_Expendables_NonEssential_9") {
  test::OnGameThread([=](ue::GameThread game_thread) {
    cv::Emit(game_thread,
             {.tick = tick,
              .data = cv::FlagSet{
                  .name = name, .old = 0, .now = 1, .setter = cv::Setter::kSetGameProgress}});
  });
}

TEST_CASE("a pickup uses its gain tick and waits for its own hold write") {
  PickupEngine e;
  const Journal journal;
  test::SetTick(185);
  e.Release(e.trigger);
  e.Give(e.trigger);
  Flag(185);  // delivered first here, as a previously queued flag job could do
  Tick(186);
  e.Save(e.hold, u"bShouldBeVisible");
  Tick(187);
  CHECK(Received().empty());

  test::SetTick(219);
  e.Save(e.hold, u"State");
  Tick(220);
  Tick(221);
  REQUIRE(Received().size() == 1);
  CHECK_EQ(Received().front().tick, 185);
  const auto& result = std::get<cv::LocationTaken>(Received().front().data);
  CHECK(result.gained);
  CHECK_EQ(result.actor, "FieldTrigger_Item_C11_12");
  CHECK_EQ(result.level, "St02_Underpass_GameBP");
  CHECK_EQ(result.article, "DA_Item_Expendables_NonEssential_9");
  CHECK_EQ(result.count, 1);
  CHECK_EQ(result.hold_name, "State");
  CHECK_EQ(result.hold_tick, 219);
  CHECK_EQ(result.hold_value, true);
  CHECK(result.hold_persistent);
  REQUIRE(result.flags.size() == 1);
  CHECK_EQ(result.flags.front().name, "IAF_Expendables_NonEssential_9");
}

TEST_CASE("interaction and unpaired gains do not make a pickup, while a hold result can") {
  PickupEngine e;
  const Journal journal;
  e.Release(e.trigger);
  Tick(101);
  e.Give(e.other_trigger);
  Tick(102);
  CHECK(Received().empty());

  CHECK_EQ(memory::Read<uint8_t>(e.other_trigger + 0x58), 1);
  CHECK_EQ(ue::Outer(ue::Object(e.other_hold)).Address(), e.other_trigger);
  e.Save(e.other_hold, u"State");
  Tick(103);
  Tick(104);
  REQUIRE(Received().size() == 1);
  const auto& result = std::get<cv::LocationTaken>(Received().front().data);
  CHECK_EQ(result.actor, "FieldTrigger_Item_C12");
  CHECK_FALSE(result.gained);
  CHECK(result.flags.empty());
}

TEST_CASE("a matched gain is reported if the hold write never arrives") {
  PickupEngine e;
  const Journal journal;
  test::SetTick(200);
  e.Release(e.trigger);
  e.Give(e.trigger);
  Flag(200);
  Tick(201);
  Flag(201, "St02_11_FirstTime");
  CHECK(Received().empty());
  test::SetTick(500);
  test::OnGameThread(cv::OnEveryTick);  // the finalization job is queued but carries over
  Tick(502);
  REQUIRE(Received().size() == 1);
  const auto& result = std::get<cv::LocationTaken>(Received().front().data);
  CHECK(result.gained);
  CHECK_FALSE(result.hold_tick.has_value());
  REQUIRE_EQ(result.flags.size(), 1);
  CHECK_EQ(result.flags.front().name, "IAF_Expendables_NonEssential_9");
}

TEST_CASE("a recorded hold write survives an interleaved gain deadline") {
  PickupEngine e;
  const Journal journal;
  test::SetTick(200);
  e.Release(e.trigger);
  e.Give(e.trigger);
  Tick(201);

  test::SetTick(500);
  e.Save(e.other_hold, u"State");  // another component, whose actor was not taken
  e.Save(e.hold, u"State");
  Tick(501);  // the hold job processes one record, then Finish runs before its second step
  CHECK(Received().empty());
  Tick(502);

  REQUIRE_EQ(Received().size(), 1);
  const auto& result = std::get<cv::LocationTaken>(Received().front().data);
  CHECK(result.gained);
  CHECK_EQ(result.hold_tick, 500);
}

TEST_CASE("a hold waits for its gain in a carried batch") {
  PickupEngine e;
  const Journal journal;
  test::SetTick(200);
  e.Give(e.other_trigger);
  e.Give(e.other_trigger);
  e.Release(e.trigger);
  e.Give(e.trigger);
  e.Save(e.hold, u"State");

  test::SetTick(201);
  test::OnGameThread(cv::OnEveryTick);
  test::RunJobs(2);  // the first unrelated gain and the hold, then the queue carries the gain job
  Tick(202);         // the next unrelated gain yields to Finish
  CHECK(Received().empty());
  Tick(203);

  REQUIRE_EQ(Received().size(), 1);
  const auto& result = std::get<cv::LocationTaken>(Received().front().data);
  CHECK(result.gained);
  CHECK_EQ(result.hold_tick, 200);
}

TEST_CASE("a save unload prevents an outstanding pickup from being published in the title") {
  PickupEngine e;
  const Journal journal;
  test::SetTick(200);
  e.Release(e.trigger);
  e.Give(e.trigger);
  Tick(201);
  test::OnGameThread([](ue::GameThread game_thread) {
    cv::Emit(game_thread, {.tick = 202, .data = cv::SaveUnloaded{.via = {}}});
  });
  Tick(501);
  Tick(502);
  CHECK(Received().empty());
}

TEST_CASE("pickup identity survives trigger destruction before queued gain work") {
  PickupEngine e;
  const Journal journal;
  test::SetTick(200);
  e.Release(e.trigger);
  e.Give(e.trigger);
  test::SetTick(201);
  test::OnGameThread(cv::OnEveryTick);
  e.memory.Write(e.trigger + FakeEngine::kObjectFlags, FakeEngine::kRfNeedLoad);
  test::RunJobs();

  test::SetTick(234);
  e.Save(e.hold, u"State");
  Tick(235);
  Tick(236);
  REQUIRE_EQ(Received().size(), 1);
  const auto& result = std::get<cv::LocationTaken>(Received().front().data);
  CHECK_EQ(result.actor, "FieldTrigger_Item_C11_12");
  CHECK_EQ(result.hold_tick, 234);
  CHECK(result.gained);
}

TEST_CASE("the elected trigger identifies a hold-only pickup after it is removed") {
  PickupEngine e;
  const Journal journal;
  e.Release(e.trigger);
  Tick(101);

  test::SetTick(134);
  e.Save(e.hold, u"State");
  e.memory.Write(e.trigger + FakeEngine::kObjectFlags, FakeEngine::kRfNeedLoad);
  e.memory.Write(e.hold + FakeEngine::kObjectFlags, FakeEngine::kRfNeedLoad);
  Tick(135);
  Tick(136);
  REQUIRE_EQ(Received().size(), 1);
  const auto& result = std::get<cv::LocationTaken>(Received().front().data);
  CHECK_EQ(result.actor, "FieldTrigger_Item_C11_12");
  CHECK_FALSE(result.gained);
  CHECK_EQ(result.hold_tick, 134);
}

}  // namespace
}  // namespace cvap
