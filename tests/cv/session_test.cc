// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The real session guard (cv/flow.h) against the fake engine: the game's flow, its online wrapper
// and its session manager laid out as the Dumper-7 SDK has them (research/engine.md, "Network mode
// and sessions"), their static queries answered by a fake ProcessEvent.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "doctest/doctest.h"

#include "base/error.h"
#include "base/memory.h"
#include "cv/connection_panel.h"
#include "cv/cv.h"
#include "cv/fake_game_thread.h"
#include "cv/flow.h"
#include "cv/ui.h"
#include "support/fake_host.h"
#include "support/fake_memory.h"
#include "ue/fake_engine.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap {
namespace {

using memory::Address;
using test::FakeEngine;

constexpr uint64_t kParm = 0x80;
constexpr uint64_t kReturnParm = 0x480;
constexpr uint32_t kNative = 0x400;
constexpr uint32_t kNativeStatic = 0x400 | 0x2000;

// What the game's queries answer, and the functions they are.
struct Answers {
  bool online = false;
  uint8_t rescue = 0;  // ERescueSignalState::Idle
  bool multiplay = false;
  int32_t other_players = 0;
  int mode_reads = 0;  // calls of BPIsOnlineMode
  Address is_online = 0, get_rescue = 0, multiplay_function = 0, other_players_function = 0;
};
Answers answers;

#ifdef CVAP_DEV
struct MouseAnswers {
  Address get = 0;
  Address controller = 0;
  Address ignore = 0;
  bool ignored = false;
  int queries = 0;
};
MouseAnswers mouse;

// The field menu FieldMenu reads: UIHelper.GetUIManager's manager and the menu its GetMenu gives.
struct MenuAnswers {
  Address get_manager = 0;
  Address get_menu = 0;
  Address manager = 0;
  Address menu = 0;
  Address string_to_name = 0;
};
MenuAnswers menus;
#endif

// The static queries' parameters: WorldContextObject at 0, the return at 8 (Dumper-7 SDK).
void SessionEvent(Address /*object*/, Address function, void* params) {
#ifdef CVAP_DEV
  // Steam SDK BaseInputController.GetInputController returns at 8, Controller.IsLookInputIgnored
  // returns its single byte at 0. Keep the short frame out of the session decoder.
  if (function == mouse.get) {
    ++mouse.queries;
    const std::span frame(static_cast<std::byte*>(params), 16);
    std::memcpy(frame.subspan(8).data(), &mouse.controller, sizeof(mouse.controller));
    return;
  }
  if (function == mouse.ignore) {
    *static_cast<std::byte*>(params) = std::byte{mouse.ignored};
    return;
  }
  // Both return an object at 8 (Steam SDK UIHelper and UIManagerComponent).
  if (function == menus.get_manager || function == menus.get_menu) {
    const Address result = function == menus.get_manager ? menus.manager : menus.menu;
    const std::span frame(static_cast<std::byte*>(params), 16);
    std::memcpy(frame.subspan(8).data(), &result, sizeof(result));
    return;
  }
  // Conv_StringToName's FString and FName (24 bytes): the name stays zero.
  if (function == menus.string_to_name) {
    const std::span frame(static_cast<std::byte*>(params), 24);
    std::ranges::fill(frame.subspan(16), std::byte{0});
    return;
  }
#endif
  const std::span bytes(static_cast<std::byte*>(params), 12);
  if (function == answers.is_online) {
    ++answers.mode_reads;
    bytes[8] = std::byte{answers.online};
  }
  if (function == answers.multiplay_function) bytes[8] = std::byte{answers.multiplay};
  if (function == answers.get_rescue) bytes[8] = std::byte{answers.rescue};
  if (function == answers.other_players_function) {
    std::memcpy(bytes.subspan(8).data(), &answers.other_players, sizeof(int32_t));
  }
}

Result<Address> NoImplementation(std::string_view /*name*/, Address /*thunk*/, Address /*vtable*/) {
  return Fail("no pattern");
}

struct SessionEngine {
  test::FakeMemory memory;
  FakeEngine fake{memory};
  Address thunk = memory.Allocate(16);
  Address vtable = memory.Allocate(std::size_t{0x40} * 8);
  Address object_type = fake.PropertyClass("ObjectProperty");
  Address bool_type = fake.PropertyClass("BoolProperty");
  Address int_type = fake.PropertyClass("IntProperty");
  Address byte_type = fake.PropertyClass("ByteProperty");
  Address flow_object = 0;
  int field_name = fake.Name("FieldAsHost");
  int title_name = fake.Name("Title");

  // With `session_manager` false the game has no AppSessionManager: its group can't resolve.
  explicit SessionEngine(bool session_manager = true) {
    answers = {};
#ifdef CVAP_DEV
    mouse = {};
    menus = {};
    AddController();
    AddFieldMenu();
#endif
    memory.Write<uint8_t>(thunk, 0xC3);
    AddFlow();
    AddOnlineWrapper(session_manager);
    ue::Globals globals = fake.Globals();
    globals.find_implementation = &NoImplementation;
    ue::SetGlobals(globals);
    test::UseFakeHost();
    test::AcceptHooks();
    test::SetTick(100);
    test::OnGameThread([](ue::GameThread game_thread) { REQUIRE(cv::OnFirstTick(game_thread)); });
    SetFlow(field_name);
  }

  SessionEngine(const SessionEngine&) = delete;
  SessionEngine& operator=(const SessionEngine&) = delete;
  SessionEngine(SessionEngine&&) = delete;
  SessionEngine& operator=(SessionEngine&&) = delete;

  ~SessionEngine() {
    test::SetEngine({});
    test::SetTick(0);
    cv::Stop();
  }

  void SetFlow(int state) { memory.Write(flow_object + 0x28, state); }

#ifdef CVAP_DEV
  void AddController() {
    // Packed with unrelated flags in APlayerController (Steam SDK, Engine_classes).
    const Address base = fake.MakeClass("Controller", fake.ObjectClass(), 0x38);
    mouse.ignore = fake.AddFunction(base, "IsLookInputIgnored", kNative, 1, 0, thunk);
    const auto result = fake.AddProperty(mouse.ignore, "ReturnValue", bool_type, 0, 1, kReturnParm);
    memory.Write<uint8_t>(result + FakeEngine::kBoolFieldMask, 0xff);
    const Address player = fake.MakeClass("PlayerController", base, 0x40);
    const auto cursor = fake.AddProperty(player, "bShowMouseCursor", bool_type, 0x38, 1);
    memory.Write<uint8_t>(cursor + FakeEngine::kBoolFieldMask, 1);
    const Address input = fake.MakeClass("BaseInputController", player, 0x40);
    mouse.get = fake.AddFunction(input, "GetInputController", kNativeStatic, 16, 8, thunk);
    fake.AddProperty(mouse.get, "WorldContext", object_type, 0, 8, kParm);
    fake.AddProperty(mouse.get, "ReturnValue", object_type, 8, 8, kReturnParm);
    SetProcessEvent(fake.AddObject("Default__BaseInputController", input, 0,
                                   FakeEngine::kRfClassDefaultObject));
    mouse.controller = fake.AddObject("ControllerInstance", input);
    SetProcessEvent(mouse.controller);
  }

  // Steam SDK UIHelper, UIManagerComponent, MenuBase and Conv_StringToName, which FieldMenu calls
  // (src/cv/internal/cv/ui.h); the menu name's conversion keeps its FName zero.
  void AddFieldMenu() {
    const Address helper = fake.MakeClass("UIHelper", fake.ObjectClass());
    menus.get_manager = AddQuery(helper, "GetUIManager", object_type, 8);
    SetProcessEvent(
        fake.AddObject("Default__UIHelper", helper, 0, FakeEngine::kRfClassDefaultObject));
    const Address manager = fake.MakeClass("UIManagerComponent", fake.ObjectClass());
    menus.get_menu = fake.AddFunction(manager, "GetMenu", kNative, 16, 8, thunk);
    fake.AddProperty(menus.get_menu, "TargetMenuName", fake.PropertyClass("NameProperty"), 0, 8,
                     kParm);
    fake.AddProperty(menus.get_menu, "ReturnValue", object_type, 8, 8, kReturnParm);
    manager_object = fake.AddObject("UIManager", manager);
    SetProcessEvent(manager_object);
    const Address menu = fake.MakeClass("MenuBase", fake.ObjectClass());
    field_menu = fake.AddObject("FieldMenu", fake.MakeClass("WDT_FieldMenu_C", menu));
    other_menu = fake.AddObject("TitleMenu", fake.MakeClass("WDT_TitleMenu_C", menu));
    const Address strings = fake.MakeClass("KismetStringLibrary", fake.ObjectClass());
    const Address name =
        fake.AddFunction(strings, "Conv_StringToName", kNativeStatic, 24, 16, thunk);
    menus.string_to_name = name;
    fake.AddProperty(name, "inString", fake.PropertyClass("StrProperty"), 0, 16, kParm);
    fake.AddProperty(name, "ReturnValue", fake.PropertyClass("NameProperty"), 16, 8, kReturnParm);
    SetProcessEvent(fake.AddObject("Default__KismetStringLibrary", strings, 0,
                                   FakeEngine::kRfClassDefaultObject));
    const Address texts = fake.MakeClass("KismetTextLibrary", fake.ObjectClass());
    const Address text = fake.AddFunction(texts, "Conv_StringToText", kNativeStatic, 40, 16, thunk);
    fake.AddProperty(text, "inString", fake.PropertyClass("StrProperty"), 0, 16, kParm);
    fake.AddProperty(text, "ReturnValue", fake.PropertyClass("TextProperty"), 16, 0x18,
                     kReturnParm);
  }
  Address manager_object = 0;
  Address field_menu = 0;
  Address other_menu = 0;
#endif

  void AddFlow() {
    const Address engine = fake.MakeClass("GameEngine", fake.ObjectClass(), 0x38);
    const Address instance = fake.MakeClass("AppGameInstance", fake.ObjectClass(), 0x38);
    const Address flow = fake.MakeClass("AppFlowManager", fake.ObjectClass(), 0x38);
    const Address transition = fake.MakeClass("AppFlowTransition", fake.ObjectClass(), 0x28);
    const Address get_event =
        fake.AddFunction(transition, "GetTransitionEvent", kNative, 1, 0, thunk);
    fake.AddProperty(get_event, "ReturnValue", fake.PropertyClass("NameProperty"), 0, 8,
                     kReturnParm);
    fake.AddProperty(engine, "GameInstance", object_type, 0x28, 8);
    fake.AddProperty(instance, "FlowManager", object_type, 0x28, 8);
    fake.AddProperty(flow, "CurrentFlowState", fake.PropertyClass("NameProperty"), 0x28, 8);
    fake.AddProperty(flow, "ActiveTransition", object_type, 0x30, 8);
    const Address engine_object = fake.AddObject("Engine", engine);
    flow_object = fake.AddObject("Flow", flow);
    const Address game = fake.AddObject("Game", instance);
    memory.Write(engine_object + 0x28, game);
    memory.Write(game + 0x28, flow_object);
    test::SetEngine(ue::Object(engine_object));
  }

  // A static query of `owner` taking WorldContextObject and returning `type` (`size` bytes).
  Address AddQuery(Address owner, std::string_view name, Address type, int32_t size) {
    const auto parms = static_cast<uint16_t>(8 + size);
    const Address function = fake.AddFunction(owner, name, kNativeStatic, parms, 8, thunk);
    fake.AddProperty(function, "WorldContextObject", object_type, 0, 8, kParm);
    const Address result = fake.AddProperty(function, "ReturnValue", type, 8, size, kReturnParm);
    if (type == bool_type) memory.Write<uint8_t>(result + FakeEngine::kBoolFieldMask, 0xFF);
    return function;
  }

  void AddOnlineWrapper(bool session_manager) {
    const Address wrapper = fake.MakeClass("AppOnlineWrapper", fake.ObjectClass(), 0xDC0);
    answers.is_online = AddQuery(wrapper, "BPIsOnlineMode", bool_type, 1);
    answers.multiplay_function = AddQuery(wrapper, "IsOnlineMultiplay", bool_type, 1);
    answers.other_players_function = AddQuery(wrapper, "GetOnlineOtherPlayerNum", int_type, 4);
    SetProcessEvent(
        fake.AddObject("Default__AppOnlineWrapper", wrapper, 0, FakeEngine::kRfClassDefaultObject));
    if (!session_manager) return;

    // ERescueSignalState's names and values (Dumper-7 SDK, Extensions).
    constexpr std::array<std::pair<std::string_view, int64_t>, 6> kStates = {{
        {"ERescueSignalState::Idle", 0},
        {"ERescueSignalState::SendingRescueSignal", 1},
        {"ERescueSignalState::ReceivingRescueSignal", 2},
        {"ERescueSignalState::CooperativeMode", 3},
        {"ERescueSignalState::EndOfCooperativeMode", 4},
        {"ERescueSignalState::ERescueSignalState_MAX", 5},
    }};
    const Address states = fake.MakeEnum("ERescueSignalState", kStates);
    const Address manager = fake.MakeClass("AppSessionManager", wrapper, 0xE30);
    const Address get_rescue =
        fake.AddFunction(manager, "GetRescueSignalState", kNativeStatic, 9, 8, thunk);
    fake.AddProperty(get_rescue, "WorldContextObject", object_type, 0, 8, kParm);
    const Address result = fake.AddProperty(get_rescue, "ReturnValue",
                                            fake.PropertyClass("EnumProperty"), 8, 1, kReturnParm);
    const Address underlying = fake.AddInnerProperty(result, "UnderlyingType", byte_type, 0, 1);
    memory.Write(result + FakeEngine::kPropertyInner, underlying);
    memory.Write(result + FakeEngine::kEnumPropertyEnum, states);
    answers.get_rescue = get_rescue;
    SetProcessEvent(fake.AddObject("Default__AppSessionManager", manager, 0,
                                   FakeEngine::kRfClassDefaultObject));
  }

  // Gives `on` the vtable whose ProcessEvent slot (0x3F, research/engine.md) answers the queries.
  void SetProcessEvent(Address on) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- a function as the game has it
    memory.Write(vtable + (Address{0x3F} * 8), reinterpret_cast<Address>(&SessionEvent));
    memory.Write(on, vtable);
  }
};

bool Quiet() {
  bool quiet = false;
  test::OnGameThread([&](ue::GameThread game_thread) {
    quiet = cv::RequireQuietSession(game_thread).has_value();
  });
  return quiet;
}

bool HostField() {
  bool ready = false;
  test::OnGameThread([&](ue::GameThread game_thread) {
    ready = cv::RequireOfflineFieldForEvidence(game_thread).has_value();
  });
  return ready;
}

Result<void> QuietResult() {
  Result<void> result;
  test::OnGameThread(
      [&](ue::GameThread game_thread) { result = cv::RequireQuietSession(game_thread); });
  return result;
}

bool FieldReady() {
  bool ready = false;
  test::OnGameThread([&](ue::GameThread game_thread) {
    ready = cv::RequireOfflineField(game_thread).has_value();
  });
  return ready;
}

}  // namespace

TEST_CASE("an Offline host field with an idle session and no other player is ready") {
  const SessionEngine engine;
  CHECK(Quiet());
  CHECK(FieldReady());
}

TEST_CASE("the game's Online mode, rescue, co-op or another player stops the field's readiness") {
  const SessionEngine engine;
  SUBCASE("Online mode") { answers.online = true; }
  SUBCASE("sending a rescue signal") { answers.rescue = 1; }
  SUBCASE("receiving rescue signals") { answers.rescue = 2; }
  SUBCASE("co-op") { answers.rescue = 3; }
  SUBCASE("co-op ending") { answers.rescue = 4; }
  SUBCASE("a rescue state past the game's enum") { answers.rescue = 5; }
  SUBCASE("multiplay") { answers.multiplay = true; }
  SUBCASE("another player") { answers.other_players = 1; }
  CHECK_FALSE(Quiet());
  CHECK_FALSE(FieldReady());
}

TEST_CASE("a quiet session is no field outside the host's world") {
  SessionEngine engine;
  engine.SetFlow(engine.title_name);
  CHECK(Quiet());
  CHECK_FALSE(FieldReady());
}

TEST_CASE("session queries that didn't resolve stop readiness, and leave the mode query alone") {
  const SessionEngine engine(false);
  CHECK_FALSE(Quiet());
  CHECK_FALSE(FieldReady());
  test::OnGameThread([](ue::GameThread game_thread) {
    const auto offline = cv::IsOffline(game_thread);
    REQUIRE(offline);
    CHECK(*offline);
  });
}

TEST_CASE("the Offline host field for evidence holds whatever the session, never Online") {
  SessionEngine engine;
  SUBCASE("quiet") { CHECK(HostField()); }
  SUBCASE("a rescue signal") {
    answers.rescue = 1;
    CHECK(HostField());
  }
  SUBCASE("another player") {
    answers.other_players = 1;
    CHECK(HostField());
  }
  SUBCASE("Online mode") {
    answers.online = true;
    CHECK_FALSE(HostField());
  }
  SUBCASE("the title") {
    engine.SetFlow(engine.title_name);
    CHECK_FALSE(HostField());
  }
}

TEST_CASE("a missing game instance is an unreadable mode, never an Online choice") {
  const SessionEngine engine;
  test::SetEngine({});
  test::OnGameThread([](ue::GameThread thread) {
    const auto mode = cv::IsOffline(thread);
    CHECK_FALSE(mode.has_value());
  });
  CHECK_FALSE(Quiet());
  CHECK_FALSE(FieldReady());
  CHECK_EQ(answers.mode_reads, 0);
}

TEST_CASE("each guard reads the network mode once") {
  const SessionEngine engine;
  CHECK(Quiet());
  CHECK_EQ(answers.mode_reads, 1);
  answers.mode_reads = 0;
  CHECK(HostField());
  CHECK_EQ(answers.mode_reads, 1);
  answers.mode_reads = 0;
  CHECK(FieldReady());
  CHECK_EQ(answers.mode_reads, 1);
}

#ifdef CVAP_DEV
namespace {

void SetSynthetic(bool refuse) {
  test::OnGameThread(
      [refuse](ue::GameThread game_thread) { cv::SetSyntheticRefusal(game_thread, refuse); });
}

bool Synthetic(const Result<void>& result) {
  return !result && result.error().message.find("synthetic") != std::string::npos;
}

}  // namespace

TEST_CASE("the synthetic refusal refuses a real quiet session, named as synthetic") {
  const SessionEngine engine;
  SetSynthetic(true);
  const auto refused = QuietResult();
  CHECK(Synthetic(refused));
  CHECK_FALSE(FieldReady());
  // Evidence of what the game gave is kept: the host field is the mode's, not the session's.
  CHECK(HostField());
  SetSynthetic(false);
  CHECK(QuietResult());
}

TEST_CASE("the synthetic refusal never lets an unsafe or unknown session through") {
  bool refuse = false;
  SUBCASE("override off") {}
  SUBCASE("override on") { refuse = true; }
  const SessionEngine engine;
  SetSynthetic(refuse);
  for (const auto& unsafe :
       {Answers{.online = true}, Answers{.rescue = 1}, Answers{.rescue = 3}, Answers{.rescue = 5},
        Answers{.multiplay = true}, Answers{.other_players = 2}}) {
    answers.online = unsafe.online;
    answers.rescue = unsafe.rescue;
    answers.multiplay = unsafe.multiplay;
    answers.other_players = unsafe.other_players;
    const auto result = QuietResult();
    CHECK_FALSE(result);
    // The real reading's refusal, never the synthetic one.
    CHECK_FALSE(Synthetic(result));
    CHECK_FALSE(FieldReady());
  }
}

TEST_CASE("the synthetic refusal can't make unresolved session queries pass") {
  const SessionEngine engine(false);
  SetSynthetic(true);
  const auto result = QuietResult();
  CHECK_FALSE(result);
  CHECK_FALSE(Synthetic(result));
  CHECK_FALSE(FieldReady());
}

TEST_CASE("an automatic Stats preview waits through a missing or unexpected owner") {
  const SessionEngine engine;
  // The preview read and the diagnostic one, each as the next tick gives it.
  const auto read = [](cv::MenuRead purpose) {
    Result<ue::Object> menu;
    test::OnGameThread(
        [&](ue::GameThread game_thread) { menu = cv::FieldMenu(game_thread, purpose); });
    return menu;
  };

  // Between owners the manager is missing, then the stock tree holds a menu of another class
  // (research/connection-ui.md, "Field menu panel"): a preview keeps waiting, a diagnostic fails.
  for (const auto& [manager, menu] : {std::pair{Address{0}, engine.field_menu},
                                      std::pair{engine.manager_object, engine.other_menu}}) {
    menus.manager = manager;
    menus.menu = menu;
    const auto preview = read(cv::MenuRead::kPreview);
    REQUIRE(preview);
    CHECK_FALSE(*preview);
    CHECK_FALSE(read(cv::MenuRead::kDiagnostic));
  }

  // The owner settles: both reads give it.
  menus.menu = engine.field_menu;
  for (const auto purpose : {cv::MenuRead::kPreview, cv::MenuRead::kDiagnostic}) {
    const auto menu = read(purpose);
    REQUIRE(menu);
    CHECK_EQ(menu->Address(), engine.field_menu);
  }
}

TEST_CASE("menu pointer reads the live cursor bit and independent look gate on each request") {
  SessionEngine e;
  test::OnGameThread([&](ue::GameThread thread) {
    for (const bool ignored : {false, true}) {
      mouse.ignored = ignored;
      for (const uint8_t flags : {uint8_t{8}, uint8_t{9}}) {
        e.memory.Write(mouse.controller + 0x38, flags);
        const auto state = cv::ReadControllerPointer(thread);
        REQUIRE(state);
        CHECK(state->show_cursor == (flags == 9));
        CHECK(state->ignore_look == ignored);
      }
    }
    CHECK_EQ(mouse.queries, 4);

    mouse.controller = e.flow_object;
    CHECK_FALSE(cv::ReadControllerPointer(thread));
    mouse.controller = 0;
    CHECK_FALSE(cv::ReadControllerPointer(thread));
  });
}

TEST_CASE("menu pointer refuses unsafe input before consulting the controller") {
  SessionEngine e;
  SUBCASE("online") { answers.online = true; }
  SUBCASE("another player") { answers.other_players = 1; }
  SUBCASE("title") { e.SetFlow(e.title_name); }
  test::OnGameThread([](ue::GameThread thread) {
    CHECK_FALSE(cv::ReadControllerPointer(thread));
    CHECK_EQ(mouse.queries, 0);
  });
}

TEST_CASE("the layer's stop turns the synthetic refusal off") {
  {
    const SessionEngine engine;
    SetSynthetic(true);
    CHECK_FALSE(Quiet());
  }  // cv::Stop, as at an unload
  const SessionEngine reloaded;
  CHECK(Quiet());
}
#endif

}  // namespace cvap
