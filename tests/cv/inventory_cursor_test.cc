// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/inventory_cursor.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

#include "doctest/doctest.h"
#include "gml/mod.h"

#include "base/memory.h"
#include "cv/connection_panel.h"
#include "cv/fake_game_thread.h"
#include "cv/modules.h"
#include "support/fake_host.h"
#include "support/fake_memory.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/fake_engine.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap {
namespace {
using memory::Address;
using test::FakeEngine;

// Steam 1.53.93354 SDK: MenuBase.bAlwaysShowMouseCursor is a whole bool (at 0x274 there; the
// fake object has 0x100 bytes, so it sits lower here), and SetBoolPropertyByName takes Object,
// PropertyName and Value at 0, 8 and 16.
constexpr int32_t kFlag = 0xF4;
constexpr uint32_t kNative = 0x400;
constexpr uint32_t kNativeStatic = 0x2400;
constexpr uint64_t kParm = 0x80;
constexpr uint64_t kReturn = 0x580;

struct Calls {
  Address getter = 0, top = 0, set = 0;
  Address listener = 0;
  int name_index = -1;
  int getter_calls = 0, top_calls = 0;
  test::FakeMemory* memory = nullptr;
  bool drop_writes = false;  // the setter finds nothing and returns, as it does by name
  bool getter_lies = false;
  bool fail_after_clear = false;
  struct Set {
    Address object;
    ue::FName name;
    bool value;
  };
  std::vector<Set> sets;
};

Calls* calls = nullptr;

void ProcessEvent(Address receiver, Address function, void* params) {
  if (function == calls->getter) {
    ++calls->getter_calls;
    const bool value = memory::Read<uint8_t>(receiver + kFlag) != 0;
    *static_cast<std::byte*>(params) = std::byte{static_cast<uint8_t>(value != calls->getter_lies)};
    return;
  }
  if (function == calls->top) {
    const std::span bytes(static_cast<std::byte*>(params), 16);
    ++calls->top_calls;
    std::memcpy(bytes.subspan(8).data(), &calls->listener, sizeof(Address));
    return;
  }
  REQUIRE(function == calls->set);
  const std::span bytes(static_cast<std::byte*>(params), 24);
  Calls::Set set{};
  std::memcpy(&set.object, bytes.data(), sizeof(Address));
  std::memcpy(&set.name, bytes.subspan(8).data(), sizeof(ue::FName));
  set.value = bytes[16] != std::byte{0};
  calls->sets.push_back(set);
  if (!calls->drop_writes && set.name.index == calls->name_index) {
    calls->memory->Write<uint8_t>(set.object + kFlag, set.value ? 1 : 0);
    if (!set.value && calls->fail_after_clear) calls->getter_lies = true;
  }
}

struct Cursor {
  test::FakeMemory memory;
  FakeEngine engine{memory};
  Calls log;
  Address thunk = memory.Allocate(16);
  Address vtable = memory.Allocate(0x200);
  Address objects = engine.PropertyClass("ObjectProperty");
  Address bools = engine.PropertyClass("BoolProperty");
  Address menu_base = 0, field_menu_class = 0, flag = 0;
  Address menu = 0, other = 0, instance = 0;

  Cursor() {
    calls = &log;
    log.memory = &memory;
    ue::SetGlobals(engine.Globals());
    const auto slot = static_cast<Address>(engine.Globals().process_event_slot);
    memory.Write(vtable + (slot * sizeof(Address)), &ProcessEvent);
    AddMenus();
    AddInput();
    AddSetter();
    AddInstance();
  }
  Cursor(const Cursor&) = delete;
  Cursor& operator=(const Cursor&) = delete;
  Cursor(Cursor&&) = delete;
  Cursor& operator=(Cursor&&) = delete;
  ~Cursor() {
    test::SetEngine({});
    calls = nullptr;
  }

  Address Object(std::string_view name, Address cls, int32_t flags = 0) {
    const Address object = engine.AddObject(name, cls, 0, flags);
    memory.Write(object, vtable);
    return object;
  }

  Address Bool(Address owner, std::string_view name, int32_t offset, uint64_t flags = 0) {
    const Address property = engine.AddProperty(owner, name, bools, offset, 1, flags);
    memory.Write<uint8_t>(property + FakeEngine::kBoolFieldMask, 0xFF);
    return property;
  }

  void AddMenus() {
    menu_base = engine.MakeClass("MenuBase", engine.ObjectClass(), 0x328);
    flag = Bool(menu_base, "bAlwaysShowMouseCursor", kFlag);
    log.name_index = memory::Read<int32_t>(flag + FakeEngine::kObjectName);
    log.getter = engine.AddFunction(menu_base, "IsAlwaysShowMouseCursor", kNative, 1, 0, thunk);
    Bool(log.getter, "ReturnValue", 0, kReturn);
    field_menu_class = engine.MakeClass("WDT_FieldMenu_C", menu_base, 0x400);
    menu = Object("WDT_FieldMenu_C_0", field_menu_class);
    other = Object("WDT_YesNoDialog_C_0", engine.MakeClass("WDT_YesNoDialog_C", menu_base, 0x400));
  }

  void AddInput() {
    const Address input = engine.MakeClass("BaseInputController", engine.ObjectClass(), 0x970);
    log.top = engine.AddFunction(input, "GetTopListenerObject", kNativeStatic, 16, 8, thunk);
    engine.AddProperty(log.top, "WorldContext", objects, 0, 8, kParm);
    engine.AddProperty(log.top, "ReturnValue", objects, 8, 8, kReturn);
    Object("Default__BaseInputController", input, FakeEngine::kRfClassDefaultObject);
  }

  void AddSetter() {
    const Address kismet = engine.MakeClass("KismetSystemLibrary", engine.ObjectClass());
    log.set = engine.AddFunction(kismet, "SetBoolPropertyByName", kNativeStatic, 24, 0xFFFF, thunk);
    engine.AddProperty(log.set, "Object", objects, 0, 8, kParm);
    engine.AddProperty(log.set, "PropertyName", engine.PropertyClass("NameProperty"), 8, 8, kParm);
    Bool(log.set, "Value", 16, kParm);
    Object("Default__KismetSystemLibrary", kismet, FakeEngine::kRfClassDefaultObject);
  }

  void AddInstance() {
    const Address game_engine = engine.MakeClass("GameEngine", engine.ObjectClass(), 0x38);
    engine.AddProperty(game_engine, "GameInstance", objects, 0x28, 8);
    const Address engine_object = engine.AddObject("Engine", game_engine);
    instance = engine.AddObject("Game", engine.MakeClass("AppGameInstance", engine.ObjectClass()));
    memory.Write(engine_object + 0x28, instance);
    test::SetEngine(ue::Object(engine_object));
  }

  static void Resolve(ue::GameThread thread) {
    std::array groups{&cv::InstanceDeclarations(), &cv::InventoryCursorDeclarations()};
    const auto result = ue::Resolve(thread, groups);
    for (const auto& error : result.errors) CHECK_MESSAGE(false, error.message);
    REQUIRE(result.errors.empty());
  }

  [[nodiscard]] bool Flag() const { return memory::Read<uint8_t>(menu + kFlag) != 0; }
  void SetFlag(bool value) { memory.Write<uint8_t>(menu + kFlag, value ? 1 : 0); }
  [[nodiscard]] ue::Object Menu() const { return ue::Object(menu); }
};

TEST_CASE("cursor restoration waits for the original menu even without a widget tree") {
  Cursor t;
  t.log.listener = t.menu;
  test::OnGameThread([&](ue::GameThread thread) {
    Cursor::Resolve(thread);
    cv::InventoryCursorState state;
    const cv::InventoryOwner owner{
        .menu = t.Menu(), .name = ue::NameOf(t.Menu()), .menu_index = ue::ObjectIndex(t.Menu())};
    const auto read = [thread](cv::InventoryOwner current) {
      return cv::InventoryCursor(thread, current.menu);
    };
    const auto write = [thread](cv::InventoryOwner current, bool value) {
      return current.ChangeCursor(thread, value);
    };
    REQUIRE(state.Update(owner, read, write));
    REQUIRE(t.Flag());
    t.log.listener = 0;

    SUBCASE("the same slot is temporarily busy") {
      t.memory.Write<int32_t>(t.menu + FakeEngine::kObjectFlags, FakeEngine::kRfNeedLoad);
      CHECK_FALSE(state.Update({}, read, write));
      CHECK_EQ(t.log.sets.size(), 1);
      t.memory.Write<int32_t>(t.menu + FakeEngine::kObjectFlags, 0);
      auto reloaded = state;
      REQUIRE(reloaded.Update({}, read, write));
      CHECK_FALSE(t.Flag());
      CHECK_EQ(t.log.sets.size(), 2);
    }
    SUBCASE("disabling while busy is retried without a card or a reload") {
      cv::ConnectionPanelWatch watch;
      watch.SetAutomatic(true);
      REQUIRE(watch.RetryCleanup(state, 1));
      REQUIRE(test::Jobs().empty());
      watch.SetAutomatic(false);
      t.memory.Write<int32_t>(t.menu + FakeEngine::kObjectFlags, FakeEngine::kRfNeedLoad);
      REQUIRE_FALSE(state.Update(thread, {}));
      REQUIRE(watch.RetryCleanup(state, 2));
      test::RunJobs();
      REQUIRE(t.Flag());
      t.memory.Write<int32_t>(t.menu + FakeEngine::kObjectFlags, 0);
      REQUIRE(watch.RetryCleanup(state, 8));
      REQUIRE(watch.RetryCleanup(state, 14));
      REQUIRE_EQ(test::Jobs().size(), 1);
      test::RunJobs();
      CHECK_FALSE(t.Flag());
      CHECK_FALSE(state.Changed());
      CHECK_EQ(t.log.sets.size(), 2);
      REQUIRE(watch.RetryCleanup(state, 14));
      CHECK(test::Jobs().empty());
    }
    SUBCASE("a different menu now occupies the slot") {
      const auto array = t.engine.Globals().guobjectarray;
      const auto items = memory::Read<Address>(array + FakeEngine::kObjObjects);
      t.memory.Write(items + (static_cast<Address>(owner.menu_index) * FakeEngine::kObjItemSize),
                     t.other);
      REQUIRE(state.Update({}, read, write));
      CHECK_EQ(t.log.sets.size(), 1);
    }
  });
}

TEST_CASE("inventory cursor shutdown with a surviving menu and no next load") {
  Cursor t;
  bool available = true;
  SUBCASE("game thread runs the final cleanup") {}
  SUBCASE("the last callback finds the menu loading") { available = false; }

  test::UseFakeHost();
  auto* saved = gml::mod::CurrentHost().State<cv::InventoryCursorState>("cvap.inventory-cursor.v1");
  REQUIRE(saved != nullptr);
  *saved = {};
  test::OnGameThread([&](ue::GameThread thread) {
    Cursor::Resolve(thread);
    cv::ConnectionPanelWatch watch;
    watch.SetAutomatic(true);
    t.log.listener = t.menu;
    REQUIRE(watch.FollowInventory(thread, *saved, t.Menu()) == true);
    REQUIRE(t.Flag());
  });

  if (!available) {
    t.memory.Write<int32_t>(t.menu + FakeEngine::kObjectFlags, FakeEngine::kRfNeedLoad);
  }
  test::SetTick(1);
  cv::RemoveConnectionPanel();
  test::SetTick(0);

  // No tick or new DLL after shutdown. A busy owner retains the preference
  // and the plain host record, with no handler attached (bounded exception #97).
  t.memory.Write<int32_t>(t.menu + FakeEngine::kObjectFlags, 0);
  CHECK_EQ(saved->Changed(), !available);
  CHECK_EQ(t.Flag(), !available);
  CHECK(test::Jobs().empty());
  *saved = {};
}

TEST_CASE("automatic inventory rechecks the same menu after failed disable readback") {
  Cursor t;
  t.log.listener = t.menu;
  test::OnGameThread([&](ue::GameThread thread) {
    Cursor::Resolve(thread);
    cv::InventoryCursorState state;
    cv::ConnectionPanelWatch watch;
    watch.SetAutomatic(true);
    REQUIRE(watch.FollowInventory(thread, state, t.Menu()) == true);
    REQUIRE(t.Flag());

    watch.SetAutomatic(false);
    t.log.fail_after_clear = true;
    REQUIRE_FALSE(state.Update(thread, {}));
    REQUIRE_FALSE(t.Flag());
    REQUIRE(state.Changed());

    watch.SetAutomatic(true);
    CHECK_FALSE(watch.FollowInventory(thread, state, t.Menu()).has_value());
    t.log.getter_lies = false;
    t.log.fail_after_clear = false;
    REQUIRE(watch.FollowInventory(thread, state, t.Menu()) == true);
    CHECK(t.Flag());
    CHECK_EQ(t.log.sets.size(), 3);

    REQUIRE(state.Update(thread, {}));
    CHECK_FALSE(t.Flag());
  });
}

TEST_CASE("automatic inventory waits for a busy menu before transferring cursor ownership") {
  Cursor t;
  const auto replacement = t.Object("WDT_FieldMenu_C_1", t.field_menu_class);
  test::OnGameThread([&](ue::GameThread thread) {
    Cursor::Resolve(thread);
    cv::InventoryCursorState state;
    cv::ConnectionPanelWatch watch;
    watch.SetAutomatic(true);
    t.log.listener = t.menu;
    REQUIRE(watch.FollowInventory(thread, state, t.Menu()) == true);
    REQUIRE(t.Flag());

    t.memory.Write<int32_t>(t.menu + FakeEngine::kObjectFlags, FakeEngine::kRfNeedLoad);
    CHECK(watch.FollowInventory(thread, state, {}) == false);
    t.log.listener = replacement;
    CHECK(watch.FollowInventory(thread, state, ue::Object(replacement)) == false);
    REQUIRE(watch.Automatic());
    REQUIRE_EQ(t.log.sets.size(), 1);

    t.memory.Write<int32_t>(t.menu + FakeEngine::kObjectFlags, 0);
    REQUIRE(watch.FollowInventory(thread, state, ue::Object(replacement)) == true);
    REQUIRE_EQ(t.log.sets.size(), 3);
    CHECK_EQ(t.log.sets[1].object, t.menu);
    CHECK_FALSE(t.log.sets[1].value);
    CHECK_EQ(t.log.sets[2].object, replacement);
    CHECK(t.log.sets[2].value);
    t.log.listener = t.other;
    CHECK(watch.FollowInventory(thread, state, ue::Object(replacement)) == false);
    CHECK_FALSE(state.Changed());
  });
}

TEST_CASE("inventory input is owned only while the field menu is the top listener") {
  Cursor t;
  test::OnGameThread([&](ue::GameThread thread) {
    Cursor::Resolve(thread);
    t.log.listener = t.menu;
    CHECK(cv::OwnsInventoryInput(thread, t.Menu()) == true);
    t.log.listener = t.other;
    CHECK(cv::OwnsInventoryInput(thread, t.Menu()) == false);
    t.log.listener = 0;
    CHECK(cv::OwnsInventoryInput(thread, t.Menu()) == false);
    CHECK_EQ(t.log.top_calls, 3);
    CHECK(t.log.sets.empty());
  });
}

TEST_CASE("inventory cursor refuses anything but the live field menu before calling the game") {
  Cursor t;
  t.log.listener = t.menu;
  ue::Object target = t.Menu();
  SUBCASE("none") { target = {}; }
  SUBCASE("another menu") { target = ue::Object(t.other); }
  SUBCASE("default") {
    target = ue::Object(t.Object("Default__WDT_FieldMenu_C", t.field_menu_class,
                                 FakeEngine::kRfClassDefaultObject));
  }
  SUBCASE("unloading") {
    t.memory.Write<int32_t>(t.menu + FakeEngine::kObjectFlags, FakeEngine::kRfNeedLoad);
  }
  test::OnGameThread([&](ue::GameThread thread) {
    Cursor::Resolve(thread);
    if (target) t.log.listener = target.Address();
    CHECK_FALSE(cv::OwnsInventoryInput(thread, target));
    CHECK_FALSE(cv::InventoryCursor(thread, target));
    CHECK_FALSE(cv::SetInventoryCursor(thread, target, true));
    CHECK_FALSE(cv::SetInventoryCursor(thread, target, false));
    CHECK_EQ(t.log.top_calls, 0);
    CHECK_EQ(t.log.getter_calls, 0);
    CHECK(t.log.sets.empty());
  });
}

TEST_CASE("inventory cursor refuses every call when its declarations don't resolve") {
  Cursor t;
  t.log.listener = t.menu;
  // A member setter would not be the static library function the declaration names.
  t.memory.Write<uint32_t>(t.log.set + FakeEngine::kFunctionFlags, kNative);
  test::OnGameThread([&](ue::GameThread thread) {
    std::array groups{&cv::InstanceDeclarations(), &cv::InventoryCursorDeclarations()};
    CHECK_FALSE(ue::Resolve(thread, groups).errors.empty());
    CHECK_FALSE(cv::OwnsInventoryInput(thread, t.Menu()));
    CHECK_FALSE(cv::InventoryCursor(thread, t.Menu()));
    CHECK_FALSE(cv::SetInventoryCursor(thread, t.Menu(), false));
    CHECK_EQ(t.log.top_calls, 0);
    CHECK_EQ(t.log.getter_calls, 0);
    CHECK(t.log.sets.empty());
  });
}

TEST_CASE("inventory cursor reads the flag only when the field and its getter agree") {
  Cursor t;
  test::OnGameThread([&](ue::GameThread thread) {
    Cursor::Resolve(thread);
    CHECK(cv::InventoryCursor(thread, t.Menu()) == false);
    t.SetFlag(true);
    CHECK(cv::InventoryCursor(thread, t.Menu()) == true);
    t.log.getter_lies = true;
    CHECK_FALSE(cv::InventoryCursor(thread, t.Menu()));
    // Ownership isn't required to read: the menu may already be closing.
    CHECK_EQ(t.log.top_calls, 0);
  });
}

TEST_CASE("inventory cursor refuses a Blueprint property that shadows the native flag") {
  Cursor t;
  test::OnGameThread([&](ue::GameThread thread) {
    t.Bool(t.field_menu_class, "bAlwaysShowMouseCursor", 0xF8);
    Cursor::Resolve(thread);
    t.log.listener = t.menu;
    CHECK_FALSE(cv::InventoryCursor(thread, t.Menu()));
    CHECK_FALSE(cv::SetInventoryCursor(thread, t.Menu(), true));
    CHECK(t.log.sets.empty());
  });
}

TEST_CASE("inventory cursor refuses a packed flag") {
  Cursor t;
  t.memory.Write<uint8_t>(t.flag + FakeEngine::kBoolFieldMask, 0x04);
  test::OnGameThread([&](ue::GameThread thread) {
    Cursor::Resolve(thread);
    t.log.listener = t.menu;
    CHECK_FALSE(cv::InventoryCursor(thread, t.Menu()));
    CHECK_FALSE(cv::SetInventoryCursor(thread, t.Menu(), true));
    CHECK(t.log.sets.empty());
  });
}

TEST_CASE("inventory cursor is enabled only by its top-listener field menu, by name") {
  Cursor t;
  test::OnGameThread([&](ue::GameThread thread) {
    Cursor::Resolve(thread);
    t.log.listener = t.other;
    CHECK_FALSE(cv::SetInventoryCursor(thread, t.Menu(), true));
    CHECK(t.log.sets.empty());
    CHECK_FALSE(t.Flag());

    t.log.listener = t.menu;
    REQUIRE(cv::SetInventoryCursor(thread, t.Menu(), true));
    REQUIRE_EQ(t.log.sets.size(), 1);
    CHECK_EQ(t.log.sets[0].object, t.menu);
    CHECK_EQ(t.log.sets[0].name.index, t.log.name_index);
    CHECK_EQ(t.log.sets[0].name.number, 0);
    CHECK(t.log.sets[0].value);
    CHECK(t.Flag());
    CHECK_FALSE(memory::Read<uint8_t>(t.other + kFlag));

    // Already set: nothing to write.
    REQUIRE(cv::SetInventoryCursor(thread, t.Menu(), true));
    CHECK_EQ(t.log.sets.size(), 1);
  });
}

TEST_CASE("inventory cursor clears without owning input, as on close or a paused unload") {
  Cursor t;
  t.SetFlag(true);
  t.log.listener = t.other;
  test::OnGameThread([&](ue::GameThread thread) {
    Cursor::Resolve(thread);
    REQUIRE(cv::SetInventoryCursor(thread, t.Menu(), false));
    REQUIRE_EQ(t.log.sets.size(), 1);
    CHECK_FALSE(t.log.sets[0].value);
    CHECK_FALSE(t.Flag());
    CHECK_EQ(t.log.top_calls, 0);
  });
}

TEST_CASE("inventory cursor fails when the by-name setter writes nothing") {
  Cursor t;
  t.log.listener = t.menu;
  t.log.drop_writes = true;
  bool enabled = true;
  SUBCASE("enable") {}
  SUBCASE("clear") {
    t.SetFlag(true);
    enabled = false;
  }
  test::OnGameThread([&](ue::GameThread thread) {
    Cursor::Resolve(thread);
    const auto result = cv::SetInventoryCursor(thread, t.Menu(), enabled);
    REQUIRE_FALSE(result);
    CHECK_EQ(result.error().message, "the cursor flag was not written");
    CHECK_EQ(t.log.sets.size(), 1);
    CHECK_EQ(t.Flag(), !enabled);
  });
}

}  // namespace
}  // namespace cvap
