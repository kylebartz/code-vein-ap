// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/pickups.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <functional>
#include <initializer_list>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "doctest/doctest.h"
#include "gml/mod.h"
#include "gml/mod_abi.h"

#include "base/error.h"
#include "base/memory.h"
#include "base/timing.h"
#include "cv/bosses.h"
#include "cv/chests.h"
#include "cv/collected_triggers.h"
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
enum class ChestState : uint8_t;
enum class FieldTriggerInputType : uint8_t;
enum class FieldTriggerBindingState : uint8_t;
enum class ArmamentDegenerationBuildType : uint8_t;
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

// What the game's implementations were given, and the gain a release makes inside its own call
// (research/pickups.md, "Award boundary").
struct Given {
  std::vector<uint8_t> inputs;
  std::vector<std::pair<Address, int32_t>> gains;
  std::function<void()> during_release;
};
Given& Natives() {
  static Given given;
  return given;
}

// Native member ABI from research/pickups.md. The fixture supplies bGetItem on success, as the
// vanilla pickup does by the end of the gain tick. A release gives inside the call
// (research/pickups.md, "Award boundary"); where Force gives isn't observed, so it gives nothing
// here.
FieldTriggerBindingState Input(void* /*actor*/, FieldTriggerInputType input, void* /*character*/,
                               bool /*bound*/) {
  Natives().inputs.push_back(static_cast<uint8_t>(input));
  const bool gives = static_cast<uint8_t>(input) == 1;
  if (gives && Natives().during_release) Natives().during_release();
  return FieldTriggerBindingState{0};
}
void Hold(void* /*component*/, const void* /*name*/, bool /*value*/, bool /*persistent*/) {}
void Gain(void* /*component*/, void* article, int32_t count) {
  Natives().gains.emplace_back(memory::AddressOf(article), count);
}

// The item chest's input override: what it was given, as Input records a ground item's.
std::vector<uint8_t>& ChestInputs() {
  static std::vector<uint8_t> inputs;
  return inputs;
}
FieldTriggerBindingState ChestInput(void* /*actor*/, FieldTriggerInputType input,
                                    void* /*character*/, bool /*bound*/) {
  ChestInputs().push_back(static_cast<uint8_t>(input));
  return FieldTriggerBindingState{0};
}
// Which body the chest's input override resolves to: its own, the pickup input's, or none.
enum class ChestInputBody : uint8_t { kOwn, kPickup, kMissing };
ChestInputBody& ChestInputResolves() {
  static ChestInputBody body = ChestInputBody::kOwn;
  return body;
}

// What the game does inside the setter's original for this test: its spawned contents and award.
std::function<void(cv::ChestState)>& DuringSetter() {
  static std::function<void(cv::ChestState)> during;
  return during;
}
void ChestRpc(void* /*actor*/, cv::ChestState state) {
  if (DuringSetter()) {
    DuringSetter()(state);
  }
}

// CharacterHelper:GetItemOrWeaponOrJinkaku's implementation (research/chests.md, "Award call"):
// each call that reaches it is an award the game made.
struct AwardCall {
  void* target = nullptr;
  void* article = nullptr;
  int32_t count = 0;
  int32_t grind = 0;
};
std::vector<AwardCall>& Awarded() {
  static std::vector<AwardCall> awarded;
  return awarded;
}
void AwardImplementation(void* target, void* article, int32_t count,
                         cv::ArmamentDegenerationBuildType /*build*/, int32_t grind) {
  Awarded().push_back({.target = target, .article = article, .count = count, .grind = grind});
}

// The boss arena's reward call and its final-phase query, as research/bosses.md has them: the
// call's host list awards through GetItemOrWeaponOrJinkaku's body, here what DuringReward does.
std::function<void()>& DuringReward() {
  static std::function<void()> during;
  return during;
}
void GainRewards(void* /*area*/) {
  const auto during = DuringReward();
  if (during) during();
}
bool& LastPhase() {
  static bool last = true;
  return last;
}
// ProcessEvent on the arena: its one called function is IsLastPhase, whose result is at 0.
void AreaProcessEvent(Address /*area*/, Address /*function*/, void* params) {
  std::memcpy(params, &LastPhase(), sizeof(bool));
}
// ProcessEvent on GameplayStatics' default object: GetPlayerCharacter gives this player, its
// result after the world context and the player index.
Address& LocalPlayer() {
  static Address player = 0;
  return player;
}
void StaticsProcessEvent(Address /*statics*/, Address /*function*/, void* params) {
  std::memcpy(memory::Pointer(memory::AddressOf(params) + 16), &LocalPlayer(), sizeof(Address));
}

// The game behind the collected triggers (cv/collected_triggers.h), through ProcessEvent: each
// trigger's state and its BindingArea's profile as SetState and ActivateAndUpdateOverlaps set them
// (research/pickups.md, "Trigger state"), the holds GetBooldata reads, and the streaming level's
// package.
struct TriggerGame {
  std::map<Address, Address> area;   // trigger -> BindingArea
  std::map<Address, int> profile;    // BindingArea -> name index
  std::map<Address, bool> hold;      // hold component -> value
  std::map<Address, Address> holds;  // trigger -> hold component
  std::vector<std::string> calls;    // "SetState", "ActivateAndUpdateOverlaps"
  int package = 0;
  int active = 0;
  int hidden = 0;
  int state_offset = 0;
  bool keep_profile = false;     // a SetState that leaves the shape as it was
  bool refuse_activate = false;  // an ActivateAndUpdateOverlaps that changes nothing
  test::FakeMemory* memory = nullptr;
};
TriggerGame& Triggers() {
  static TriggerGame game;
  return game;
}
void TriggerProcessEvent(Address object, Address function, void* params) {
  TriggerGame& game = Triggers();
  const std::string name = ue::ObjectName(ue::Object(function));
  const Address at = memory::AddressOf(params);
  const auto set = [&](uint8_t state) {
    game.calls.push_back(name);
    game.memory->Write(object + static_cast<Address>(game.state_offset), state);
    if (!game.keep_profile) {
      game.profile[game.area.at(object)] = state == 1 ? game.active : game.hidden;
    }
  };
  const auto name_result = [&](int index) {
    const std::array<int32_t, 2> value = {index, 0};
    std::memcpy(memory::Pointer(at), value.data(), sizeof(value));
  };
  if (name == "SetState") {
    uint8_t state = 0;
    std::memcpy(&state, memory::Pointer(at), 1);
    set(state);
  } else if (name == "ActivateAndUpdateOverlaps") {
    if (game.refuse_activate) {
      game.calls.push_back(name);
    } else {
      set(1);
    }
  } else if (name == "GetCollisionProfileName") {
    name_result(game.profile.at(object));
  } else if (name == "GetWorldAssetPackageFName") {
    name_result(game.package);
  } else if (name == "GetBooldata") {
    const bool value = game.hold[object];
    std::memcpy(memory::Pointer(at + 16), &value, 1);
  } else {
    FAIL("unexpected call ", name);
  }
}

Result<Address> Implementation(std::string_view name, Address /*thunk*/, Address vtable) {
  if (name == "BossAreaBase:MulticastGainRewards" && vtable != 0) {
    return std::bit_cast<Address>(&GainRewards);
  }
  if (name == "FieldTriggerItemBase:ProcessInputButtonEvent") return std::bit_cast<Address>(&Input);
  if (name == "HoldStateComponent:SetBooldata") return std::bit_cast<Address>(&Hold);
  if (name == "ItemComponent:RPCServer_GainItem") return std::bit_cast<Address>(&Gain);
  if (name == "ChestBase:Server_SetChestState") return std::bit_cast<Address>(&ChestRpc);
  if (name == "ItemChestBase:ProcessInputButtonEvent") {
    switch (ChestInputResolves()) {
      case ChestInputBody::kOwn:
        return std::bit_cast<Address>(&ChestInput);
      case ChestInputBody::kPickup:
        return std::bit_cast<Address>(&Input);
      case ChestInputBody::kMissing:
        return Fail("no pattern");
    }
  }
  if (name == "CharacterHelper:GetItemOrWeaponOrJinkaku") {
    return std::bit_cast<Address>(&AwardImplementation);
  }
  return Fail("no pattern");
}

template <typename Fn>
bool Hooked(Fn original) {
  return std::ranges::any_of(test::Hooks(), [&](const auto& hook) {
    return memory::AddressOf(hook.target) == std::bit_cast<Address>(original);
  });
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
  Address trigger_class = fake.MakeClass("FieldTriggerBase", fake.ObjectClass(), 0x30);
  Address item_class = fake.MakeClass("FieldTriggerItemBase", trigger_class, 0x6A8);
  Address hold_class = fake.MakeClass("HoldStateComponent", fake.ObjectClass());
  Address component_class = fake.MakeClass("ItemComponent", fake.ObjectClass());
  Address actor_class = fake.MakeClass("Actor", fake.ObjectClass());
  Address human_class = fake.MakeClass("HumanCommonBase", actor_class);
  Address package = fake.AddObject("/Game/Maps/St02_Underpass_GameBP", fake.PackageClass());
  Address world = fake.AddObject("St02_Underpass_GameBP", fake.ObjectClass(), package);
  Address level = fake.AddObject("PersistentLevel", fake.ObjectClass(), world);
  Address trigger = fake.AddObject("FieldTrigger_Item_C11_12", item_class, level);
  Address other_trigger = fake.AddObject("FieldTrigger_Item_C12", item_class, level);
  Address chest_contents_class = fake.MakeClass("BP_FieldTriggerItemWithin_C", item_class, 0x6A8);
  Address hold = fake.AddObject("HoldState", hold_class, trigger);
  Address other_hold = fake.AddObject("HoldState", hold_class, other_trigger);
  Address article = fake.AddObject("DA_Item_Expendables_NonEssential_9", article_class);
  Address player = fake.AddObject("BP_Player_C_0", human_class, level);
  Address component = fake.AddObject("Item", component_class, player);
  Address bool_type = fake.PropertyClass("BoolProperty");
  Address object_type = fake.PropertyClass("ObjectProperty");
  Address string_type = fake.PropertyClass("StrProperty");
  Address int_type = fake.PropertyClass("IntProperty");
  Address engine_object = 0;
  Address engine_class = 0;
  Address chest_base_class = 0;
  Address flow_object = 0;
  Address chest = 0;
  Address other_chest = 0;
  Address builds = 0;
  Address chest_article = 0;
  Address boss_area = 0;
  Address hammer = 0;
  Address oath = 0;
  int field_name = 0;
  int title_name = 0;

  PickupEngine() {
    Natives() = {};
    ChestInputs().clear();
    memory.Write<uint8_t>(thunk, 0xC3);
    for (const auto cls : {item_class, hold_class, component_class}) {
      fake.AddObject("Default", cls, 0, FakeEngine::kRfClassDefaultObject);
    }
    AddTriggerProperties();
    AddFunctions();
    AddFlow();
    AddChest();
    AddGrants();
    AddBoss();
    AddCollectedTriggers();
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

  ~PickupEngine() {
    // The collected triggers' record outlives the fixture where there is no host state, and their
    // game its memory. A failure here is the test's own, already reported by its checks.
    try {
      test::OnGameThread(cv::ReleaseCollectedTriggers);
      Triggers().memory = nullptr;
    } catch (...) {  // NOLINT(bugprone-empty-catch) -- a destructor must not throw
    }
    SetFlow(title_name);
    test::OnGameThread(cv::OnEveryTick);
    test::RunJobs();
    test::SetEngine({});
    cv::Stop();
    DuringReward() = nullptr;
    LastPhase() = true;
    ChestInputResolves() = ChestInputBody::kOwn;
  }

  void SetFlow(int state) {
    memory.Write(flow_object + 0x28, state);
    test::SetEngine(ue::Object(engine_object));
  }

  void AddFlow() {
    // The flow observer caches FNames. Preserve their identities across fixture instances.
    field_name = fake.Name("FieldAsHost");
    title_name = fake.Name("Title");
    engine_class = fake.MakeClass("GameEngine", fake.ObjectClass(), 0x38);
    const Address engine = engine_class;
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
    engine_object = fake.AddObject("Engine", engine);
    flow_object = fake.AddObject("Flow", flow);
    const Address game = fake.AddObject("Game", instance);
    memory.Write(engine_object + 0x28, game);
    memory.Write(game + 0x28, flow_object);
  }

  void AddChest() {
    constexpr std::array<std::pair<std::string_view, int64_t>, 3> kStates = {{
        {"Wait", 0},
        {"Opening", 1},
        {"Opened", 2},
    }};
    chest_base_class = fake.MakeClass("ChestBase", trigger_class, 0x48);
    const Address base = chest_base_class;
    const Address item = fake.MakeClass("ItemChestBase", base, 0x58);
    fake.AddObject("Default__ChestBase", base, 0, FakeEngine::kRfClassDefaultObject);
    fake.AddObject("Default__ItemChestBase", item, 0, FakeEngine::kRfClassDefaultObject);
    const Address states = fake.MakeEnum("EFieldTriggerChestState", kStates);
    EnumProperty(base, "ChestState", 0x30, states, 0);
    fake.AddProperty(base, "HoldStateFlagName", string_type, 0x38, 16);
    const Address set = fake.AddFunction(base, "Server_SetChestState", kNative, 1, 0xFFFF, thunk);
    EnumProperty(set, "InState", 0, states, kParm);
    const Address spawn = fake.AddFunction(base, "SpawnContents", kNative, 1, 0, thunk);
    BoolProperty(spawn, "ReturnValue", 0, kReturnParm);

    const Address drop = fake.MakeStruct("STR_DropItemInfo", 16);
    fake.AddProperty(drop, "ItemArticle", object_type, 0, 8);
    fake.AddProperty(drop, "ItemCount", int_type, 8, 4);
    fake.AddProperty(drop, "Grind", int_type, 12, 4);
    const Address contents =
        fake.AddProperty(item, "SpawnItemInfos", fake.PropertyClass("ArrayProperty"), 0x48, 16);
    const Address row = fake.AddInnerProperty(contents, "SpawnItemInfos",
                                              fake.PropertyClass("StructProperty"), 0, 16);
    memory.Write(contents + FakeEngine::kPropertyInner, row);
    memory.Write(row + FakeEngine::kPropertyInner, drop);
    chest_article = fake.AddObject("DA_WeaponArticle_LargeSword_A", article_class);
    chest = AddItemChest(item, "BP_ItemBox_638");
    other_chest = AddItemChest(item, "BP_ItemBox3_1607");
  }

  // An item chest in Wait with one row of the chest's article.
  Address AddItemChest(Address item_chest_class, std::string_view name) {
    const Address actor = fake.AddObject(name, item_chest_class, level);
    SetString(actor + 0x38, u"State");
    const Address data = memory.Allocate(16);
    memory.Write(data, chest_article);
    memory.Write(data + 8, int32_t{1});
    memory.Write(actor + 0x48, data);
    memory.Write(actor + 0x50, int32_t{1});
    return actor;
  }

  // The grants group (src/cv/grants.cc), so the award guard can install. Only the award is called.
  static constexpr uint32_t kStatic = kNative | 0x2000;
  void AddGrants() {
    constexpr uint64_t kOut = kParm | 0x100;
    const Address helper = fake.MakeClass("CharacterHelper", fake.ObjectClass());
    const auto function = [&](Address owner, std::string_view name,
                              std::initializer_list<std::pair<std::string_view, Address>> params,
                              Address returns = 0, uint32_t flags = kStatic) {
      const Address f = fake.AddFunction(owner, name, flags, 32, returns ? 24 : 0xFFFF, thunk);
      int offset = 0;
      for (const auto& [param, type] : params) {
        if (type == bool_type) {
          BoolProperty(f, param, offset, kParm);
        } else {
          fake.AddProperty(f, param, type, offset, type == int_type ? 4 : 8, kParm);
        }
        offset += 8;
      }
      if (returns == bool_type) {
        BoolProperty(f, "ReturnValue", 24, kReturnParm);
      } else if (returns != 0) {
        fake.AddProperty(f, "ReturnValue", returns, 24, returns == int_type ? 4 : 8, kReturnParm);
      }
      return f;
    };
    const Address award =
        fake.AddFunction(helper, "GetItemOrWeaponOrJinkaku", kStatic, 32, 0xFFFF, thunk);
    fake.AddProperty(award, "target", object_type, 0, 8, kParm);
    fake.AddProperty(award, "ItemArticle", object_type, 8, 8, kParm);
    fake.AddProperty(award, "ItemCount", int_type, 16, 4, kParm);
    EnumProperty(award, "DegenerationType", 20, builds, kParm);
    fake.AddProperty(award, "Grind", int_type, 24, 4, kParm);
    function(helper, "AcquireBloodCode",
             {{"target", object_type},
              {"Article", object_type},
              {"bIsForced", bool_type},
              {"NoIndication", bool_type}},
             bool_type);
    function(helper, "AcquireKetsugi",
             {{"target", object_type}, {"Article", object_type}, {"bIsForced", bool_type}},
             bool_type);
    for (const auto* const name : {"IsDeath", "IsDying", "IsPlayingScenarioSequence"}) {
      function(helper, name, {{"target", object_type}}, bool_type);
    }
    for (const auto* const name :
         {"GetRegenerationHealValueLevel", "GetRegenerationUsageCountLevel", "GetExp"}) {
      function(helper, name, {{"target", object_type}}, int_type);
    }
    function(helper, "SetRegenerationHealValueLevel",
             {{"target", object_type}, {"InLevel", int_type}});
    function(helper, "SetRegenerationUsageCountLevel",
             {{"target", object_type}, {"InLevel", int_type}});
    function(helper, "AddExp", {{"target", object_type}, {"Value", int_type}});

    const Address scenario = fake.MakeClass("ScenarioManager", fake.ObjectClass());
    function(scenario, "IsScenarioPlaying", {{"WorldContextObject", object_type}}, bool_type);
    function(scenario, "IsDirectSequencePlaying", {{"WorldContextObject", object_type}}, bool_type);
    const Address input = fake.MakeClass("BaseInputController", fake.ObjectClass());
    function(input, "GetMouseEventBlockingMenu", {{"WorldContext", object_type}}, object_type);
    fake.MakeClass("FieldIndicatorUIComponent", fake.ObjectClass());
    const Address indicator = fake.MakeClass("FieldIndicatorUIComponentIF", fake.ObjectClass());
    const Address notify = fake.AddFunction(indicator, "NotifyItemGet", kNative, 24, 16, thunk);
    fake.AddProperty(notify, "Item", object_type, 0, 8, kParm);
    fake.AddProperty(notify, "Count", int_type, 8, 4, kParm);
    EnumProperty(notify, "DegenerationType", 12, builds, kParm);
    fake.AddProperty(notify, "Grind", int_type, 13, 4, kParm);
    BoolProperty(notify, "ReturnValue", 17, kReturnParm);
    // research/native-ui.md, "Popup message": an FText (0x18), a float and a bool.
    const Address popup = fake.AddFunction(indicator, "ShowPopupMessage", kNative, 32, 29, thunk);
    fake.AddProperty(popup, "Message", fake.PropertyClass("TextProperty"), 0, 0x18, kParm);
    fake.AddProperty(popup, "Duration", fake.PropertyClass("FloatProperty"), 0x18, 4, kParm);
    BoolProperty(popup, "bPlaySound", 0x1C, kParm);
    BoolProperty(popup, "ReturnValue", 0x1D, kReturnParm);
    const Address ui = fake.MakeClass("UIHelper", fake.ObjectClass());
    function(ui, "GetUIManager", {{"WorldContextObject", object_type}}, object_type);
    constexpr std::array<std::pair<std::string_view, int64_t>, 1> kFades = {{{"Unfade", 0}}};
    const Address fade = fake.AddFunction(ui, "GetFadeState", kStatic, 24, 18, thunk);
    fake.AddProperty(fade, "WorldContextObject", object_type, 0, 8, kParm);
    EnumProperty(fade, "FadeType", 8, fake.MakeEnum("EN_FadeType", kFades), kOut);
    BoolProperty(fade, "IsInTransition", 9, kOut);
    BoolProperty(fade, "ReturnValue", 18, kReturnParm);
    const Address manager = fake.MakeClass("UIManagerComponent", fake.ObjectClass());
    function(manager, "IsAnyExclusiveMenuOpen",
             {{"CallerMenuName", fake.PropertyClass("NameProperty")}}, bool_type, kNative);
  }

  // Oliver's arena (research/bosses.md, "Live battles") at compact offsets: its defeat symbol, one
  // host row of the Sledgehammer, a co-op row, and the player GetPlayerCharacter gives.
  void AddBoss() {
    constexpr std::array<std::pair<std::string_view, int64_t>, 4> kPhases = {{
        {"PrePhase1", 0},
        {"Phase1", 1},
        {"PrePhase2", 2},
        {"Phase2", 3},
    }};
    const Address area_class = fake.MakeClass("BossAreaBase", actor_class, 0xA0);
    const Address vtable = memory.Allocate(0x200);
    memory.Write(vtable + 0x1F8, std::bit_cast<Address>(&AreaProcessEvent));
    const Address area_default =
        fake.AddObject("Default__BossAreaBase", area_class, 0, FakeEngine::kRfClassDefaultObject);
    memory.Write(area_default, vtable);
    EnumProperty(area_class, "CurrentPhase", 0x28, fake.MakeEnum("EBossAreaPhase", kPhases), 0);
    fake.AddProperty(area_class, "BossAreaId", fake.PropertyClass("NameProperty"), 0x30, 8);
    fake.AddProperty(area_class, "BossDefeatSymbol", string_type, 0x38, 16);
    fake.AddProperty(area_class, "AppendBossDefeatSymbol", string_type, 0x48, 16);
    BoolProperty(area_class, "bNotGoal", 0x58, 0);
    BoolProperty(area_class, "bIsLastBoss", 0x59, 0);
    BoolProperty(area_class, "bIsActiveBossArea", 0x5A, 0);
    BoolProperty(area_class, "bIsBossDefeated", 0x5B, 0);
    const Address reward = fake.MakeStruct("BossAreaReward", 0x40);
    fake.AddProperty(reward, "ItemArticle", object_type, 0, 8);
    fake.AddProperty(reward, "ItemCount", int_type, 8, 4);
    BoolProperty(reward, "GainOnlyOnce", 0x18, 0);
    fake.AddProperty(reward, "SymbolForGainOnlyOnce", string_type, 0x20, 16);
    const Address cooperative = fake.MakeStruct("BossAreaCooperativePlayReward", 0x10);
    fake.AddProperty(cooperative, "RewardArticle", object_type, 0, 8);
    fake.AddProperty(cooperative, "Count", int_type, 8, 4);
    const auto list = [&](std::string_view name, int32_t offset, Address type, int32_t stride) {
      const Address array =
          fake.AddProperty(area_class, name, fake.PropertyClass("ArrayProperty"), offset, 16);
      const Address row =
          fake.AddInnerProperty(array, name, fake.PropertyClass("StructProperty"), 0, stride);
      memory.Write(array + FakeEngine::kPropertyInner, row);
      memory.Write(row + FakeEngine::kPropertyInner, type);
    };
    list("BossAreaRewards", 0x60, reward, 0x40);
    list("BossAreaRewardsToGuest", 0x70, reward, 0x40);
    list("CooperativePlayRewardToHost", 0x80, cooperative, 0x10);
    list("CooperativePlayRewardToGuest", 0x90, cooperative, 0x10);
    const Address last = fake.AddFunction(area_class, "IsLastPhase", kNative, 1, 0, thunk);
    BoolProperty(last, "ReturnValue", 0, kReturnParm);
    fake.AddFunction(area_class, "MulticastGainRewards", kNative, 0, 0xFFFF, thunk);

    const Address enemy = fake.AddObject("St02_Underpass_Enemy", fake.ObjectClass(), package);
    const Address enemy_level = fake.AddObject("PersistentLevel", fake.ObjectClass(), enemy);
    boss_area = fake.AddObject("BP_BossArea_St02", area_class, enemy_level);
    memory.Write(boss_area, vtable);
    memory.Write<uint8_t>(boss_area + 0x28, 1);  // Phase1, Oliver's last (research/bosses.md)
    SetString(boss_area + 0x38, u"Boss_St02");
    hammer = fake.AddObject("DA_WeaponArticle_Hammer_A_Col2", article_class);
    oath = fake.AddObject("DA_Item_Other_EnhanceOath_2", article_class);
    SetRows({{hammer, 1}});
    const Address co_op = memory.Allocate(0x10);
    memory.Write(co_op, oath);
    memory.Write(co_op + 8, int32_t{1});
    memory.Write(boss_area + 0x80, co_op);
    memory.Write(boss_area + 0x88, int32_t{1});

    const Address statics = fake.MakeClass("GameplayStatics", fake.ObjectClass());
    const Address statics_vtable = memory.Allocate(0x200);
    memory.Write(statics_vtable + 0x1F8, std::bit_cast<Address>(&StaticsProcessEvent));
    memory.Write(
        fake.AddObject("Default__GameplayStatics", statics, 0, FakeEngine::kRfClassDefaultObject),
        statics_vtable);
    const Address get = fake.AddFunction(statics, "GetPlayerCharacter", kStatic, 24, 16, thunk);
    fake.AddProperty(get, "WorldContextObject", object_type, 0, 8, kParm);
    fake.AddProperty(get, "PlayerIndex", int_type, 8, 4, kParm);
    fake.AddProperty(get, "ReturnValue", object_type, 16, 8, kReturnParm);
    LocalPlayer() = player;
  }

  // What the collected triggers read (cv/collected_triggers.h, and the arena gate's and the world's
  // groups it uses), the layouts from Dumper-7's SDK of Steam 1.53.93354 where an offset matters:
  // the main world streams this fixture's level as St02_Underpass_GameBP, whose actors are the two
  // items and the two chests, each with a BindingArea, Active, and an unset hold.
  static constexpr int kTriggerState = 0x68;
  static constexpr int kBindingArea = 0x60;
  static constexpr Address kLevelActors = 0xA0;  // ULevel::Actors
  Address streaming = 0;
  Address trigger_vtable = 0;
  Address sphere_class = 0;
  std::array<Address, 4> trigger_actors{};

  // The triggers' and their holds' calls through TriggerProcessEvent, and the chests' holds, for
  // the collected triggers' tests only: the other tests' calls on them reach no ProcessEvent.
  void UseTriggerEvents() {
    for (const Address actor : trigger_actors) {
      memory.Write(actor, trigger_vtable);
      memory.Write(actor + 0x28, Triggers().holds.at(actor));  // a chest's too
      memory.Write(Triggers().holds.at(actor), trigger_vtable);
    }
    test::SetEngine(ue::Object(engine_object));  // the main world, through its viewport
  }

  void AddCollectedTriggers() {
    TriggerGame& game = Triggers();
    game = {};
    game.memory = &memory;
    game.state_offset = kTriggerState;
    game.active = fake.Name("OverlapAllDynamic");
    game.hidden = fake.Name("NoCollision");
    game.package = fake.Name("/Game/Environment/St02_Underpass/Maps/St02_Underpass_GameBP");
    trigger_vtable = memory.Allocate(0x200);
    const Address vtable = trigger_vtable;
    memory.Write(vtable + 0x1F8, std::bit_cast<Address>(&TriggerProcessEvent));
    const auto function = [&](Address owner, std::string_view name, uint16_t size,
                              uint16_t returns) {
      return fake.AddFunction(owner, name, kNative, size, returns, thunk);
    };
    const Address name_type = fake.PropertyClass("NameProperty");

    // The world group (cv/instance.cc) on the fixture's engine.
    fake.AddProperty(engine_class, "GameViewport", object_type, 0x30, 8);
    const Address viewport_class = fake.MakeClass("GameViewportClient", fake.ObjectClass(), 0x30);
    fake.AddProperty(viewport_class, "World", object_type, 0x28, 8);

    // The arena gate's group (cv/arena_gate.cc).
    const Address world_class = fake.MakeClass("World", fake.ObjectClass(), 0x38);
    const Address levels = fake.AddProperty(world_class, "StreamingLevels",
                                            fake.PropertyClass("ArrayProperty"), 0x28, 16);
    memory.Write(levels + FakeEngine::kPropertyInner,
                 fake.AddInnerProperty(levels, "StreamingLevels", object_type, 0, 8));
    const Address streaming_class = fake.MakeClass("LevelStreaming", fake.ObjectClass(), 0x30);
    fake.AddProperty(streaming_class, "LoadedLevel", object_type, 0x28, 8);
    fake.AddProperty(function(streaming_class, "GetWorldAssetPackageFName", 8, 0), "ReturnValue",
                     name_type, 0, 8, kReturnParm);
    fake.AddProperty(function(actor_class, "K2_GetRootComponent", 8, 0), "ReturnValue", object_type,
                     0, 8, kReturnParm);
    const Address overlapping = function(actor_class, "IsOverlappingActor", 9, 8);
    fake.AddProperty(overlapping, "Other", object_type, 0, 8, kParm);
    BoolProperty(overlapping, "ReturnValue", 8, kReturnParm);
    fake.MakeClass("TriggerVolume", actor_class);
    const Address primitive = fake.MakeClass("PrimitiveComponent", fake.ObjectClass());
    fake.MakeClass("BrushComponent", primitive);
    constexpr std::array<std::pair<std::string_view, int64_t>, 2> kChannels = {
        {{"ECC_WorldStatic", 0}, {"ECC_Pawn", 2}}};
    constexpr std::array<std::pair<std::string_view, int64_t>, 2> kResponses = {
        {{"ECR_Overlap", 1}, {"ECR_Block", 2}}};
    constexpr std::array<std::pair<std::string_view, int64_t>, 1> kEnabled = {{{"QueryOnly", 1}}};
    const Address channel = fake.MakeEnum("ECollisionChannel", kChannels);
    const Address response = fake.MakeEnum("ECollisionResponse", kResponses);
    const Address get_response = function(primitive, "GetCollisionResponseToChannel", 2, 1);
    EnumProperty(get_response, "Channel", 0, channel, kParm);
    EnumProperty(get_response, "ReturnValue", 1, response, kReturnParm);
    const Address set_response = function(primitive, "SetCollisionResponseToChannel", 2, 0xFFFF);
    EnumProperty(set_response, "Channel", 0, channel, kParm);
    EnumProperty(set_response, "NewResponse", 1, response, kParm);
    fake.AddProperty(function(primitive, "GetCollisionProfileName", 8, 0), "ReturnValue", name_type,
                     0, 8, kReturnParm);
    fake.AddProperty(function(primitive, "SetCollisionProfileName", 8, 0xFFFF),
                     "InCollisionProfileName", name_type, 0, 8, kParm);
    EnumProperty(function(primitive, "GetCollisionObjectType", 1, 0), "ReturnValue", 0, channel,
                 kReturnParm);
    EnumProperty(function(primitive, "GetCollisionEnabled", 1, 0), "ReturnValue", 0,
                 fake.MakeEnum("ECollisionEnabled", kEnabled), kReturnParm);

    // The collected triggers' own group.
    constexpr std::array<std::pair<std::string_view, int64_t>, 2> kStates = {
        {{"Hidden", 0}, {"Active", 1}}};
    const Address states = fake.MakeEnum("EFieldTriggerState", kStates);
    EnumProperty(trigger_class, "State", kTriggerState, states, 0);
    EnumProperty(function(trigger_class, "SetState", 1, 0xFFFF), "InState", 0, states, kParm);
    function(trigger_class, "ActivateAndUpdateOverlaps", 0, 0xFFFF);
    fake.AddProperty(item_class, "BindingArea", object_type, kBindingArea, 8);
    fake.AddProperty(chest_base_class, "BindingArea", object_type, kBindingArea, 8);
    sphere_class = fake.MakeClass("SphereComponent", primitive);
    const Address box = fake.MakeClass("BoxComponent", primitive);

    // The level: the main world streams it; its actors, each Active with its own area and hold.
    trigger_actors = {trigger, other_trigger, chest, other_chest};
    for (const Address actor : trigger_actors) {
      const bool is_chest = actor == chest || actor == other_chest;
      const Address area = fake.AddObject("BindingArea", is_chest ? box : sphere_class, actor);
      memory.Write(area, vtable);
      memory.Write(actor + kBindingArea, area);
      memory.Write<uint8_t>(actor + kTriggerState, 1);
      game.area[actor] = area;
      game.profile[area] = game.active;
      Address actor_hold = actor == trigger ? hold : other_hold;
      if (is_chest) actor_hold = fake.AddObject("HoldState", hold_class, actor);
      game.holds[actor] = actor_hold;
      game.hold[actor_hold] = false;
    }
    SetLevelActors(trigger_actors);

    streaming = fake.AddObject("St02_Underpass_GameBP_Streaming", streaming_class);
    memory.Write(streaming, vtable);
    memory.Write(streaming + 0x28, level);
    const Address main = fake.AddObject("St02_Underpass_P", world_class);
    const Address list = memory.Allocate(8);
    memory.Write(list, streaming);
    memory.Write(main + 0x28, list);
    memory.Write(main + 0x30, int32_t{1});
    memory.Write(main + 0x34, int32_t{1});
    const Address viewport = fake.AddObject("GameViewport", viewport_class);
    memory.Write(viewport + 0x28, main);
    memory.Write(engine_object + 0x30, viewport);
  }

  void SetLevelActors(std::span<const Address> list) {
    const Address actors = memory.Allocate(list.size() * sizeof(Address));
    for (std::size_t i = 0; i < list.size(); ++i) memory.Write(actors + (i * 8), list[i]);
    memory.Write(level + kLevelActors, actors);
    memory.Write(level + kLevelActors + 8, static_cast<int32_t>(list.size()));
    memory.Write(level + kLevelActors + 12, static_cast<int32_t>(list.size()));
  }

  // After UseTriggerEvents: `names.size()` more untaken ground items in the level, each as the
  // Coin is made, Active with its own BindingArea and hold; the level's actors are the four and
  // these.
  std::vector<Address> AddGroundItems(std::span<const std::string> names) {
    TriggerGame& game = Triggers();
    std::vector<Address> items;
    for (const std::string& name : names) {
      const Address item = fake.AddObject(name, item_class, level);
      const Address item_hold = fake.AddObject("HoldState", hold_class, item);
      const Address area = fake.AddObject("BindingArea", sphere_class, item);
      memory.Write(item, trigger_vtable);
      memory.Write(item_hold, trigger_vtable);
      memory.Write(area, trigger_vtable);
      SetString(item + 0x30, u"State");
      memory.Write(item + 0x48, article);
      memory.Write(item + 0x54, int32_t{1});
      memory.Write(item + 0x41, uint8_t{1});
      memory.Write(item + 0x28, item_hold);
      memory.Write(item + kBindingArea, area);
      memory.Write<uint8_t>(item + kTriggerState, 1);
      game.area[item] = area;
      game.profile[area] = game.active;
      game.holds[item] = item_hold;
      game.hold[item_hold] = false;
      items.push_back(item);
    }
    std::vector<Address> all(trigger_actors.begin(), trigger_actors.end());
    all.insert(all.end(), items.begin(), items.end());
    SetLevelActors(all);
    return items;
  }

  [[nodiscard]] static uint8_t TriggerState(Address actor) {
    return memory::Read<uint8_t>(actor + kTriggerState);
  }
  [[nodiscard]] static bool Shape(Address actor, int profile) {
    return Triggers().profile.at(Triggers().area.at(actor)) == profile;
  }
  static void SetHold(Address actor, bool value) {
    Triggers().hold[Triggers().holds.at(actor)] = value;
  }

  // The arena's host rows, each an article and its count.
  void SetRows(std::initializer_list<std::pair<Address, int32_t>> rows) {
    const Address data = memory.Allocate(0x40 * std::max<std::size_t>(rows.size(), 1));
    Address row = data;
    for (const auto& [row_article, count] : rows) {
      memory.Write(row, row_article);
      memory.Write(row + 8, count);
      row += 0x40;
    }
    memory.Write(boss_area + 0x60, data);
    memory.Write(boss_area + 0x68, static_cast<int32_t>(rows.size()));
  }

  // The arena's reward call through its hook, with `during` as what its original awards.
  void GainBossRewards(uint64_t tick, std::function<void()> during) const {
    test::SetTick(tick);
    DuringReward() = std::move(during);
    Detour (&GainRewards)(memory::Pointer(boss_area));
    DuringReward() = nullptr;
  }

  void SetChestState(uint8_t state, Address actor = 0) {
    if (actor == 0) actor = chest;
    const auto detour = Detour(&ChestRpc);
    detour(memory::Pointer(actor), cv::ChestState{state});
    memory.Write(actor + 0x30, state);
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
    builds = fake.MakeEnum("EArmamentDegenerationBuildType", kBuilds);
    EnumProperty(item_class, "DegenerationType", 0x50, builds, 0);
    fake.AddProperty(item_class, "HoldStateFlagName", string_type, 0x30, 16);
    BoolProperty(item_class, "bIsHoldStateExec", 0x41, 0);
    fake.AddProperty(item_class, "ItemArticle", object_type, 0x48, 8);
    fake.AddProperty(item_class, "ItemCount", int_type, 0x54, 4);
    BoolProperty(item_class, "bGetItem", 0x58, 0);
    fake.AddProperty(trigger_class, "HoldState", object_type, 0x28, 8);
    fake.AddProperty(article_class, "ArticleFlagSymbol", string_type, 0x50, 16);
  }

  void AddFunctions() {
    constexpr std::array<std::pair<std::string_view, int64_t>, 5> kInputs = {{
        {"PressDecide", 0},
        {"ReleaseDecide", 1},
        {"PressCancel", 2},
        {"ReleaseCancel", 3},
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
    const Address get_bool = fake.AddFunction(hold_class, "GetBooldata", kNative, 17, 16, thunk);
    fake.AddProperty(get_bool, "Name", string_type, 0, 16, kParm);
    BoolProperty(get_bool, "ReturnValue", 16, kReturnParm);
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

  // A release (ReleaseDecide, 1), or another input such as Force (4).
  void Release(Address actor, FieldTriggerInputType input = FieldTriggerInputType{1}) const {
    const auto detour = Detour(&Input);
    detour(memory::Pointer(actor), input, memory::Pointer(player), false);
  }
  // A release whose original gives the trigger's article, as the game's does.
  void ReleaseGiving(Address actor, FieldTriggerInputType input = FieldTriggerInputType{1}) {
    Natives().during_release = [this, actor] { Give(actor); };
    Release(actor, input);
    Natives().during_release = nullptr;
  }
  void Press(Address actor, FieldTriggerInputType type) const { Release(actor, type); }
  // A spawned chest contents actor holding the chest's own row (research/chests.md).
  Address AddContents(std::string_view name = "BP_FieldTriggerItemWithin_C_0") {
    const Address contents = fake.AddObject(name, chest_contents_class, level);
    memory.Write(contents + 0x48, chest_article);
    memory.Write(contents + 0x54, int32_t{1});
    return contents;
  }
  // The player's release of a chest's prompt (ReleaseDecide), or another input, through its hook.
  void ReleaseChest(Address actor = 0,
                    FieldTriggerInputType input = FieldTriggerInputType{1}) const {
    const auto detour = Detour(&ChestInput);
    detour(memory::Pointer(actor == 0 ? chest : actor), input, memory::Pointer(player), false);
  }
  // A player's opening as the game makes it (research/chests.md, window 2): the release in Wait,
  // then Wait -> Opening -> Opened at `tick`, with `during` run inside the Opened call. Without the
  // input hook the release isn't seen.
  void Open(uint64_t tick, std::function<void()> during, Address actor = 0) {
    SetChestState(0, actor);
    if (Hooked(&ChestInput)) ReleaseChest(actor);
    OpenReleased(tick, std::move(during), actor);
  }
  // The rest of an opening whose release came before.
  void OpenReleased(uint64_t tick, std::function<void()> during, Address actor = 0) {
    SetChestState(1, actor);
    test::SetTick(tick);
    DuringSetter() = [during = std::move(during)](cv::ChestState state) {
      if (state == cv::ChestState{2}) during();
    };
    SetChestState(2, actor);
    DuringSetter() = nullptr;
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

// The award call as the item input override makes it, through the guard.
void CallAward(Address target, Address award_article, int32_t count = 1, int32_t grind = 0) {
  const auto detour = Detour(&AwardImplementation);
  detour(memory::Pointer(target), memory::Pointer(award_article), count,
         cv::ArmamentDegenerationBuildType{0}, grind);
}
// Oliver's reward as the AP layer names it (data/catalog.json, 611003).
constexpr cv::BossRule kOliver{.defeat_symbol = "Boss_St02",
                               .article = "DA_WeaponArticle_Hammer_A_Col2",
                               .count = 1,
                               .keep_check = [](ue::GameThread) noexcept { return true; }};
void ReplaceBoss(std::optional<cv::BossRule> rule) {
  test::OnGameThread([&](ue::GameThread game_thread) { cv::SetBossRule(game_thread, rule); });
}
void Replace(std::optional<cv::GroundRule> rule) {
  test::OnGameThread([&](ue::GameThread game_thread) { cv::SetChestRules(game_thread, {rule}); });
}

std::vector<cv::Event>& Received() {
  static std::vector<cv::Event> received;
  return received;
}

void Receive(ue::GameThread /*game_thread*/, const cv::Event& event) {
  if (std::holds_alternative<cv::LocationTaken>(event.data) ||
      std::holds_alternative<cv::ChestOpened>(event.data) ||
      std::holds_alternative<cv::BossRewards>(event.data)) {
    Received().push_back(event);
  }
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

TEST_CASE("a spawned chest item with gain and hold evidence makes no pickup location") {
  PickupEngine e;
  const Journal journal;
  e.memory.Write(e.trigger + FakeEngine::kObjectClass, e.chest_contents_class);

  test::SetTick(200);
  e.Release(e.trigger);
  e.Give(e.trigger);
  Tick(201);
  test::SetTick(234);
  e.Save(e.hold, u"State");
  Tick(235);
  Tick(501);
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

TEST_CASE(
    "a restored open chest emits nothing and a completed opening carries its tick and contents") {
  PickupEngine e;
  const Journal journal;
  e.SetFlow(e.field_name);
  Tick(101);

  // Restored chests go straight from Wait to Opened (research/chests.md).
  e.SetChestState(2);
  Tick(102);
  CHECK(Received().empty());

  e.SetChestState(0);
  e.SetChestState(1);
  Tick(103);
  CHECK(Received().empty());
  e.SetChestState(2);

  test::SetTick(104);
  test::OnGameThread(cv::OnEveryTick);
  Flag(102, "OtherTick");
  Flag(103, "WAF_LargeSword_A");
  test::RunJobs();
  REQUIRE_EQ(Received().size(), 1);
  CHECK_EQ(Received().front().tick, 103);
  const auto& opened = std::get<cv::ChestOpened>(Received().front().data);
  CHECK_EQ(opened.actor, "BP_ItemBox_638");
  CHECK_EQ(opened.level, "St02_Underpass_GameBP");
  CHECK_EQ(opened.hold_name, "State");
  REQUIRE_EQ(opened.contents.size(), 1);
  CHECK_EQ(opened.contents.front().article, "DA_WeaponArticle_LargeSword_A");
  CHECK_EQ(opened.contents.front().count, 1);
  REQUIRE_EQ(opened.flags.size(), 1);
  CHECK_EQ(opened.flags.front().name, "WAF_LargeSword_A");
}

TEST_CASE("a live field query sees a transition before the tick observer") {
  PickupEngine e;
  e.SetFlow(e.field_name);
  const Address transition =
      e.fake.AddObject("ToTitle_FromFieldAsHost_ViaQuitGameNormaly", e.fake.ObjectClass());
  test::OnGameThread([&](ue::GameThread game_thread) {
    cv::OnEveryTick(game_thread);
    CHECK(cv::InField(game_thread));
    const auto before = cv::InFieldNow(game_thread);
    REQUIRE(before);
    CHECK(*before);

    // The engine can set ActiveTransition before it replaces the last settled state.
    e.memory.Write(e.flow_object + 0x30, transition);
    const auto during = cv::InFieldNow(game_thread);
    REQUIRE(during);
    CHECK_FALSE(*during);
    CHECK(cv::InField(game_thread));

    cv::OnEveryTick(game_thread);
    e.SetFlow(e.title_name);
    e.memory.Write(e.flow_object + 0x30, Address{0});
    const auto change = cv::WatchFlow(game_thread);
    REQUIRE(change);
    REQUIRE(change->event);
    REQUIRE(std::holds_alternative<cv::SaveUnloaded>(*change->event));
    CHECK_EQ(std::get<cv::SaveUnloaded>(*change->event).via,
             "ToTitle_FromFieldAsHost_ViaQuitGameNormaly");
  });
}

TEST_CASE("a save unload drops an opening whose job carried over to the next save") {
  PickupEngine e;
  const Journal journal;
  e.SetFlow(e.field_name);
  Tick(101);
  e.SetChestState(1);
  e.SetChestState(2);
  test::SetTick(102);
  test::OnGameThread(cv::OnEveryTick);

  e.SetFlow(e.title_name);
  test::SetTick(103);
  test::OnGameThread(cv::OnEveryTick);
  e.SetFlow(e.field_name);
  Tick(104);
  CHECK(Received().empty());
}

constexpr cv::GroundRule kFirstChest{.level = "St02_Underpass_GameBP",
                                     .actor = "BP_ItemBox_638",
                                     .award = cv::GroundAward::kReplace,
                                     .reason = {}};
constexpr auto kForce = FieldTriggerInputType{4};

const cv::ChestOpened& OnlyOpening() {
  REQUIRE_EQ(Received().size(), 1);
  return std::get<cv::ChestOpened>(Received().front().data);
}

TEST_CASE("the replaced chest's own spawned award is withheld once, inside its opening") {
  PickupEngine e;
  const Journal journal;
  Awarded().clear();
  e.SetFlow(e.field_name);
  Tick(101);
  Replace(kFirstChest);
  const Address contents = e.AddContents();

  // The spawned actor's release makes the award; a second identical one in the same call is not
  // the contents' and stays native.
  e.Open(103, [&] {
    e.Press(contents, kForce);
    CallAward(e.player, e.chest_article);
    CallAward(e.player, e.chest_article);
  });
  CHECK_EQ(Awarded().size(), 1);
  Tick(104);
  Tick(105);
  CHECK(OnlyOpening().award_withheld);

  // A later identical award, outside the opening, is given.
  Received().clear();
  Awarded().clear();
  CallAward(e.player, e.chest_article);
  CHECK_EQ(Awarded().size(), 1);
}

TEST_CASE("a chest award is withheld only for its own contents, target, article and tick") {
  PickupEngine e;
  const Journal journal;
  e.SetFlow(e.field_name);
  Tick(101);
  const Address contents = e.AddContents();
  const auto opening = [&](uint64_t tick, const std::function<void()>& during) {
    Awarded().clear();
    Received().clear();
    e.Open(tick, during);
    Tick(tick + 1);
    Tick(tick + 2);
    return Awarded().size();
  };
  const auto own_award = [&] {
    e.Press(contents, kForce);
    CallAward(e.player, e.chest_article);
  };

  SUBCASE("no replaced chest") {
    CHECK_EQ(opening(110, own_award), 1);
    CHECK_FALSE(OnlyOpening().award_withheld);
  }
  SUBCASE("another chest is replaced") {
    Replace(cv::GroundRule{.level = "St02_Underpass_GameBP",
                           .actor = "BP_ItemBox2_1139",
                           .award = cv::GroundAward::kReplace,
                           .reason = {}});
    CHECK_EQ(opening(110, own_award), 1);
  }
  SUBCASE("a ground item of the same weapon is released before the award") {
    Replace(kFirstChest);
    e.memory.Write(e.trigger + 0x48, e.chest_article);
    CHECK_EQ(opening(110,
                     [&] {
                       e.Press(contents, kForce);
                       e.Release(e.trigger);
                       CallAward(e.player, e.chest_article);
                     }),
             1);
    CHECK_FALSE(OnlyOpening().award_withheld);
  }
  SUBCASE("the award is not the contents' row") {
    Replace(kFirstChest);
    CHECK_EQ(opening(110,
                     [&] {
                       e.Press(contents, kForce);
                       CallAward(e.player, e.article);
                       CallAward(e.player, e.chest_article);
                     }),
             2);
    CHECK_EQ(opening(120,
                     [&] {
                       e.Press(contents, kForce);
                       CallAward(e.player, e.chest_article, 2);
                     }),
             1);
    CHECK_EQ(opening(130,
                     [&] {
                       e.Press(contents, kForce);
                       CallAward(e.player, e.chest_article, 1, 3);
                     }),
             1);
  }
  SUBCASE("the award goes to another character") {
    Replace(kFirstChest);
    const Address other = e.fake.AddObject("BP_Partner_C_0", e.actor_class, e.level);
    CHECK_EQ(opening(110,
                     [&] {
                       e.Press(contents, kForce);
                       CallAward(other, e.chest_article);
                     }),
             1);
  }
  SUBCASE("a placed item, not spawned contents, is released") {
    Replace(kFirstChest);
    e.memory.Write(e.trigger + 0x48, e.chest_article);
    CHECK_EQ(opening(110,
                     [&] {
                       e.Release(e.trigger);
                       CallAward(e.player, e.chest_article);
                     }),
             1);
  }
  SUBCASE("the award comes without the contents' release, or after the opening's tick") {
    Replace(kFirstChest);
    CHECK_EQ(opening(110, [&] { CallAward(e.player, e.chest_article); }), 1);
    test::Logged().clear();
    CHECK_EQ(opening(120, [&] { e.Press(contents, kForce); }), 0);
    bool reported = false;
    for (const auto& line : test::Logged()) {
      reported |= line.find("made no award of its own") != std::string::npos;
    }
    CHECK(reported);
    CallAward(e.player, e.chest_article);
    CHECK_EQ(Awarded().size(), 1);
  }
  SUBCASE("a restored chest goes from Wait to Opened") {
    // Even after an accepted release: only Opening -> Opened is an opening.
    Replace(kFirstChest);
    Awarded().clear();
    e.SetChestState(0);
    e.ReleaseChest();
    DuringSetter() = [&](cv::ChestState /*state*/) { own_award(); };
    e.SetChestState(2);
    DuringSetter() = nullptr;
    CHECK_EQ(Awarded().size(), 1);
  }
  SUBCASE("a restored chest with nothing released arms nothing and emits nothing") {
    // #113's cold Continue: the game set the opened chest straight from Wait to Opened, running
    // SpawnContents inside, and nothing was released (research/chests.md, window 2).
    // Even after an accepted release: only Opening -> Opened is an opening.
    Replace(kFirstChest);
    Awarded().clear();
    Received().clear();
    e.SetChestState(0);
    e.ReleaseChest();
    test::SetTick(140);
    e.SetChestState(2);

    // An armed guard left over would be reported by the tick's cleanup.
    test::Logged().clear();
    Tick(141);
    Tick(142);
    for (const auto& line : test::Logged()) {
      CHECK_EQ(line.find("made no award of its own"), std::string::npos);
    }
    CHECK(Received().empty());

    CallAward(e.player, e.chest_article);
    CHECK_EQ(Awarded().size(), 1);
  }
}

TEST_CASE("a save load forgets the replaced chest") {
  PickupEngine e;
  const Journal journal;
  e.SetFlow(e.field_name);
  Tick(101);
  Replace(kFirstChest);
  test::OnGameThread([](ue::GameThread game_thread) {
    cv::Emit(game_thread, {.tick = 101, .data = cv::SaveLoaded{.via = {}}});
  });
  const Address contents = e.AddContents();
  Awarded().clear();
  e.Open(110, [&] {
    e.Press(contents, kForce);
    CallAward(e.player, e.chest_article);
  });
  CHECK_EQ(Awarded().size(), 1);
}

constexpr cv::GroundRule kRefuseFirstChest{.level = "St02_Underpass_GameBP",
                                           .actor = "BP_ItemBox_638",
                                           .award = cv::GroundAward::kRefuse,
                                           .reason = u"unavailable"};

bool LoggedLine(std::string_view prefix) {
  return std::ranges::any_of(test::Logged(),
                             [&](const std::string& line) { return line.starts_with(prefix); });
}

TEST_CASE("a refused chest's release becomes the game's cancel and its reason is shown once") {
  PickupEngine e;
  const Journal journal;
  e.SetFlow(e.field_name);
  Tick(101);
  Replace(kRefuseFirstChest);
  test::Logged().clear();
  test::SetTick(110);
  e.ReleaseChest();
  e.ReleaseChest(0, kForce);
  // The press, and the player's own cancels, are the game's.
  e.ReleaseChest(0, FieldTriggerInputType{0});
  e.ReleaseChest(0, FieldTriggerInputType{2});
  e.ReleaseChest(0, FieldTriggerInputType{3});
  CHECK_EQ(ChestInputs(), std::vector<uint8_t>{3, 3, 0, 2, 3});
  for (uint64_t tick = 111; tick < 200; ++tick) Tick(tick);
  // The fake's popup fails, which is logged: the notice was tried once (research/native-ui.md).
  CHECK_EQ(
      std::ranges::count_if(test::Logged(),
                            [](const std::string& line) {
                              return line.starts_with("error: pickups: the refusal notice failed");
                            }),
      1);
  CHECK(LoggedLine("info: chests: refused the opening of BP_ItemBox_638 at tick 110"));
  CHECK(Received().empty());
}

TEST_CASE("only the ruled item chest's release is the rule's, though the body may be shared") {
  PickupEngine e;
  e.SetFlow(e.field_name);
  Tick(101);
  Replace(kRefuseFirstChest);
  // Another chest, a ground item reaching a shared base body, and a release without a character.
  e.ReleaseChest(e.other_chest);
  e.ReleaseChest(e.trigger);
  const auto detour = Detour(&ChestInput);
  detour(memory::Pointer(e.chest), FieldTriggerInputType{1}, nullptr, false);
  CHECK_EQ(ChestInputs(), std::vector<uint8_t>{1, 1, 1});

  // A rule that isn't a refusal never changes the input.
  for (const auto award : {cv::GroundAward::kVanilla, cv::GroundAward::kReplace}) {
    ChestInputs().clear();
    Replace(cv::GroundRule{.level = kFirstChest.level,
                           .actor = kFirstChest.actor,
                           .award = award,
                           .reason = u"unavailable"});
    e.ReleaseChest();
    CHECK_EQ(ChestInputs(), std::vector<uint8_t>{1});
  }
}

TEST_CASE("Underground chest rules keep the sixth release independent of the other five") {
  PickupEngine e;
  const Journal journal;
  e.SetFlow(e.field_name);
  Tick(101);

  // The six placement keys from data/catalog.json and data/underground.json.
  const auto refuse = [](std::string_view actor) {
    return cv::GroundRule{.level = kFirstChest.level,
                          .actor = actor,
                          .award = cv::GroundAward::kRefuse,
                          .reason = u"unavailable"};
  };
  cv::ChestRules rules{refuse("BP_ItemBox2_1139"), refuse("BP_ItemBox3_1607"),
                       refuse("BP_ItemBox4_2171"), refuse("BP_ItemBox6_3891"),
                       refuse("BP_ItemBox7_4718"), kFirstChest};
  const auto publish = [&] {
    test::OnGameThread([&](ue::GameThread thread) { cv::SetChestRules(thread, rules); });
  };
  publish();
  e.SetChestState(0);
  e.ReleaseChest();
  e.ReleaseChest(e.other_chest);
  CHECK_EQ(ChestInputs(), std::vector<uint8_t>{1, 3});

  // The other chest's refusal and a new rule table cannot cancel an accepted opening.
  rules = {};
  publish();
  const Address contents = e.AddContents();
  Awarded().clear();
  e.OpenReleased(120, [&] {
    e.Press(contents, kForce);
    CallAward(e.player, e.chest_article);
  });
  Tick(121);
  Tick(122);
  CHECK(Awarded().empty());
  CHECK(OnlyOpening().award_withheld);

  ChestInputs().clear();
  e.ReleaseChest(e.other_chest);
  CHECK_EQ(ChestInputs(), std::vector<uint8_t>{1});
}

TEST_CASE("an accepted opening keeps the rule of its release when the rule changes before it") {
  PickupEngine e;
  const Journal journal;
  e.SetFlow(e.field_name);
  Tick(101);
  const Address contents = e.AddContents();
  const auto own_award = [&] {
    e.Press(contents, kForce);
    CallAward(e.player, e.chest_article);
  };
  // The release, then the rule as it is by Opening, then the opening (research/chests.md: about
  // 77 ticks from release to Opened).
  const auto opening = [&](std::optional<cv::GroundRule> at_release,
                           std::optional<cv::GroundRule> at_opening) {
    Awarded().clear();
    Received().clear();
    Replace(at_release);
    e.SetChestState(0);
    e.ReleaseChest();
    Tick(110);
    Replace(at_opening);
    e.OpenReleased(150, own_award);
    Tick(151);
    Tick(152);
    return Awarded().size();
  };
  constexpr cv::GroundRule kVanillaFirstChest{.level = kFirstChest.level,
                                              .actor = kFirstChest.actor,
                                              .award = cv::GroundAward::kVanilla,
                                              .reason = {}};

  SUBCASE("replaced at the release, then refused, vanilla or none") {
    for (const auto& later : {std::optional{kRefuseFirstChest}, std::optional{kVanillaFirstChest},
                              std::optional<cv::GroundRule>{}}) {
      CHECK_EQ(opening(kFirstChest, later), 0);
      CHECK(OnlyOpening().award_withheld);
    }
  }
  SUBCASE("vanilla or none at the release, then replaced") {
    for (const auto& first : {std::optional{kVanillaFirstChest}, std::optional<cv::GroundRule>{}}) {
      CHECK_EQ(opening(first, kFirstChest), 1);
      CHECK_FALSE(OnlyOpening().award_withheld);
    }
  }
  SUBCASE("another chest opened meanwhile is not the accepted one") {
    Replace(kFirstChest);
    e.SetChestState(0);
    e.ReleaseChest();
    Awarded().clear();
    Received().clear();
    e.Open(120, own_award, e.other_chest);
    Tick(121);
    Tick(122);
    CHECK_EQ(Awarded().size(), 1);
    CHECK_FALSE(OnlyOpening().award_withheld);

    // The accepted chest's own opening still withholds its award, once.
    Awarded().clear();
    Received().clear();
    e.OpenReleased(130, own_award);
    Tick(131);
    Tick(132);
    CHECK(Awarded().empty());
    CHECK(OnlyOpening().award_withheld);
  }
  SUBCASE("a save load forgets an accepted release") {
    Replace(kFirstChest);
    e.SetChestState(0);
    e.ReleaseChest();
    test::OnGameThread([](ue::GameThread game_thread) {
      cv::Emit(game_thread, {.tick = 101, .data = cv::SaveLoaded{.via = {}}});
    });
    Replace(kFirstChest);
    Awarded().clear();
    e.OpenReleased(140, own_award);
    CHECK_EQ(Awarded().size(), 1);
  }
}

TEST_CASE("a chest input body that is missing or another hook's leaves every chest vanilla") {
  for (const auto body : {ChestInputBody::kMissing, ChestInputBody::kPickup}) {
    CAPTURE(static_cast<int>(body));
    ChestInputResolves() = body;
    test::Logged().clear();
    PickupEngine e;
    const Journal journal;
    CHECK(LoggedLine("error: chests: no input hook, so no chest is refused or replaced: "));
    CHECK_FALSE(Hooked(&ChestInput));
    CHECK(Hooked(&AwardImplementation));

    // The guard is installed, yet a replaced chest's opening keeps its award, as a vanilla one.
    e.SetFlow(e.field_name);
    Tick(101);
    Replace(kFirstChest);
    const Address contents = e.AddContents();
    Awarded().clear();
    e.Open(110, [&] {
      e.Press(contents, kForce);
      CallAward(e.player, e.chest_article);
    });
    Tick(111);
    Tick(112);
    CHECK_EQ(Awarded().size(), 1);
    CHECK_FALSE(OnlyOpening().award_withheld);
  }
}

// --- The collected triggers (cv/collected_triggers.h).

constexpr std::array kCoinAndChest{
    cv::CollectedPlacement{.level = "St02_Underpass_GameBP", .actor = "FieldTrigger_Item_C11_12"},
    cv::CollectedPlacement{.level = "St02_Underpass_GameBP", .actor = "BP_ItemBox_638"}};

Result<cv::CollectedTriggers> SetCollected(std::span<const cv::CollectedPlacement> collected) {
  Result<cv::CollectedTriggers> result = Fail("not run");
  test::OnGameThread([&](ue::GameThread game_thread) {
    result = cv::SetCollectedTriggers(game_thread, collected);
  });
  return result;
}

std::vector<std::string> TriggerCalls() { return std::exchange(Triggers().calls, {}); }

TEST_CASE("a collected ground item and chest are hidden once and shown again only when unlisted") {
  PickupEngine engine;
  engine.UseTriggerEvents();
  const int active = Triggers().active;
  const int hidden = Triggers().hidden;

  CHECK_EQ(SetCollected(kCoinAndChest), cv::CollectedTriggers::kSettled);
  CHECK_EQ(TriggerCalls(), std::vector<std::string>{"SetState", "SetState"});
  for (const Address actor : {engine.trigger, engine.chest}) {
    CHECK_EQ(PickupEngine::TriggerState(actor), 0);
    CHECK(PickupEngine::Shape(actor, hidden));
  }
  // Neither the other item nor the other chest is touched; nothing is set twice.
  CHECK_EQ(PickupEngine::TriggerState(engine.other_trigger), 1);
  CHECK_EQ(PickupEngine::TriggerState(engine.other_chest), 1);
  CHECK(cv::CollectedTriggersHeld());
  CHECK_EQ(SetCollected(kCoinAndChest), cv::CollectedTriggers::kSettled);
  CHECK(TriggerCalls().empty());

  // Only the chest listed: the Coin is shown again.
  CHECK_EQ(SetCollected(std::span(kCoinAndChest).last(1)), cv::CollectedTriggers::kSettled);
  CHECK_EQ(TriggerCalls(), std::vector<std::string>{"ActivateAndUpdateOverlaps"});
  CHECK_EQ(PickupEngine::TriggerState(engine.trigger), 1);
  CHECK(PickupEngine::Shape(engine.trigger, active));

  // The unload shows what is left.
  test::OnGameThread(cv::ReleaseCollectedTriggers);
  CHECK_EQ(TriggerCalls(), std::vector<std::string>{"ActivateAndUpdateOverlaps"});
  CHECK_EQ(PickupEngine::TriggerState(engine.chest), 1);
  CHECK_FALSE(cv::CollectedTriggersHeld());
}

TEST_CASE("a taken, opened or busy trigger, or one not as the game made it, is never hidden") {
  PickupEngine engine;
  engine.UseTriggerEvents();
  const auto coin = std::span(kCoinAndChest).first(1);
  const auto chest = std::span(kCoinAndChest).last(1);

  SUBCASE("a taken item: its hold") {
    PickupEngine::SetHold(engine.trigger, true);
    CHECK_EQ(SetCollected(coin), cv::CollectedTriggers::kSettled);
  }
  SUBCASE("a taken item: bGetItem") {
    engine.memory.Write<uint8_t>(engine.trigger + 0x58, 1);
    CHECK_EQ(SetCollected(coin), cv::CollectedTriggers::kSettled);
  }
  SUBCASE("an opened chest") {
    engine.memory.Write<uint8_t>(engine.chest + 0x30, 2);
    CHECK_EQ(SetCollected(chest), cv::CollectedTriggers::kSettled);
  }
  SUBCASE("a chest's hold") {
    PickupEngine::SetHold(engine.chest, true);
    CHECK_EQ(SetCollected(chest), cv::CollectedTriggers::kSettled);
  }
  SUBCASE("a chest opening: tried again") {
    engine.memory.Write<uint8_t>(engine.chest + 0x30, 1);
    CHECK_EQ(SetCollected(chest), cv::CollectedTriggers::kRetry);
  }
  SUBCASE("a release under way: tried again") {
    engine.Release(engine.trigger);
    CHECK_EQ(SetCollected(coin), cv::CollectedTriggers::kRetry);
  }
  SUBCASE("hidden by something else") {
    engine.memory.Write<uint8_t>(engine.trigger + PickupEngine::kTriggerState, 0);
    Triggers().profile[Triggers().area.at(engine.trigger)] = Triggers().hidden;
    CHECK_EQ(SetCollected(coin), cv::CollectedTriggers::kSettled);
    // And never shown by this module.
    CHECK_EQ(SetCollected({}), cv::CollectedTriggers::kSettled);
    CHECK_EQ(PickupEngine::TriggerState(engine.trigger), 0);
  }
  SUBCASE("another profile") {
    Triggers().profile[Triggers().area.at(engine.trigger)] = engine.fake.Name("BlockAll");
    CHECK_EQ(SetCollected(coin), cv::CollectedTriggers::kSettled);
  }
  SUBCASE("the level not loaded yet: nothing read, tried again") {
    engine.memory.Write(engine.streaming + 0x28, Address{0});
    CHECK_EQ(SetCollected(kCoinAndChest), cv::CollectedTriggers::kRetry);
  }
  CHECK(TriggerCalls().empty());
  CHECK_FALSE(cv::CollectedTriggersHeld());
}

TEST_CASE("a hide that doesn't read back is put back at once, and the next is still tried") {
  PickupEngine engine;
  engine.UseTriggerEvents();
  Triggers().keep_profile = true;
  CHECK_FALSE(SetCollected(kCoinAndChest));
  CHECK_EQ(TriggerCalls(), std::vector<std::string>{"SetState", "ActivateAndUpdateOverlaps",
                                                    "SetState", "ActivateAndUpdateOverlaps"});
  CHECK_EQ(PickupEngine::TriggerState(engine.chest), 1);
  CHECK_EQ(PickupEngine::TriggerState(engine.trigger), 1);
  CHECK_FALSE(cv::CollectedTriggersHeld());
}

TEST_CASE("a hidden trigger used, changed or gone is left as it is") {
  PickupEngine engine;
  engine.UseTriggerEvents();
  const auto coin = std::span(kCoinAndChest).first(1);
  REQUIRE_EQ(SetCollected(coin), cv::CollectedTriggers::kSettled);
  REQUIRE_EQ(TriggerCalls(), std::vector<std::string>{"SetState"});
  SUBCASE("taken while hidden") {
    PickupEngine::SetHold(engine.trigger, true);
    CHECK_EQ(SetCollected({}), cv::CollectedTriggers::kSettled);
  }
  SUBCASE("changed by something else while hidden") {
    Triggers().profile[Triggers().area.at(engine.trigger)] = Triggers().active;
    CHECK_EQ(SetCollected({}), cv::CollectedTriggers::kSettled);
  }
  CHECK(TriggerCalls().empty());
  CHECK_FALSE(cv::CollectedTriggersHeld());
}

// The hot-reload host's state, as game-mod-libs' host keeps it (hot-reload/host/host.cc,
// HostState): one zero-filled block per name, made at its first ask, and none (null) for a later
// ask of the same name with another size. Its blocks outlive every load of the DLL.
std::map<std::string, std::vector<std::byte>>& ReloadBlocks() {
  static std::map<std::string, std::vector<std::byte>> blocks;
  return blocks;
}
void* ReloadBlock(void* /*ctx*/, const char* name, std::size_t size) {
  const auto [block, made] = ReloadBlocks().try_emplace(name, size);
  return block->second.size() == size ? block->second.data() : nullptr;
}
// After the fixture's UseFakeHost: the fake host with that state, empty.
void UseReloadState() {
  ReloadBlocks().clear();
  gml_mod_host raw = gml::mod::CurrentHost().Raw();
  raw.state = &ReloadBlock;
  gml::mod::CurrentHost() = gml::mod::Host(raw);
}

// A record as the four-slot DLL (62338c4 and before) kept it in its block
// "cvap.collected-triggers.hidden.v1": the trigger's object slot, then its address.
struct FourSlotRecord {
  int32_t slot = -1;
  Address actor = 0;
};
using FourSlotBlock = std::array<FourSlotRecord, 4>;
constexpr const char* kFourSlotName = "cvap.collected-triggers.hidden.v1";

std::vector<std::byte>& FourSlotBytes() {
  auto& block = ReloadBlocks().try_emplace(kFourSlotName, sizeof(FourSlotBlock)).first->second;
  REQUIRE_EQ(block.size(), sizeof(FourSlotBlock));
  return block;
}
FourSlotBlock FourSlotRecords() {
  FourSlotBlock records;
  std::memcpy(records.data(), FourSlotBytes().data(), sizeof(records));
  return records;
}
void SetFourSlotRecords(const FourSlotBlock& records) {
  std::memcpy(FourSlotBytes().data(), records.data(), sizeof(records));
}

// Every ground item of the Underground catalog: the Coin, its neighbor and 25 more.
struct ManyGroundItems {
  std::vector<std::string> names;
  std::vector<Address> items;
  std::vector<cv::CollectedPlacement> placements;

  explicit ManyGroundItems(PickupEngine& engine) {
    for (int i = 0; i < 25; ++i) names.push_back(std::format("FieldTrigger_Item_Many_{}", i));
    items = {engine.trigger, engine.other_trigger};
    const std::vector<Address> more = engine.AddGroundItems(names);
    items.insert(items.end(), more.begin(), more.end());
    placements = {{.level = "St02_Underpass_GameBP", .actor = "FieldTrigger_Item_C11_12"},
                  {.level = "St02_Underpass_GameBP", .actor = "FieldTrigger_Item_C12"}};
    for (const std::string& name : names) {
      placements.push_back({.level = "St02_Underpass_GameBP", .actor = name});
    }
  }
};

TEST_CASE("all 27 collected ground items are hidden, and shown again across a reload") {
  PickupEngine engine;
  engine.UseTriggerEvents();
  UseReloadState();
  const ManyGroundItems many(engine);
  REQUIRE_EQ(many.placements.size(), 27);

  CHECK_EQ(SetCollected(many.placements), cv::CollectedTriggers::kSettled);
  CHECK_EQ(TriggerCalls(), std::vector<std::string>(27, "SetState"));
  for (const Address item : many.items) CHECK_EQ(PickupEngine::TriggerState(item), 0);
  CHECK_EQ(SetCollected(many.placements), cv::CollectedTriggers::kSettled);
  CHECK(TriggerCalls().empty());

  // A later load starts with only the host's blocks: keep them, clear everything this load holds
  // (the release shows and forgets all 27), then put back the game and the blocks as they were.
  const std::map<std::string, std::vector<std::byte>> persisted = ReloadBlocks();
  test::OnGameThread(cv::ReleaseCollectedTriggers);
  REQUIRE_EQ(TriggerCalls(), std::vector<std::string>(27, "ActivateAndUpdateOverlaps"));
  REQUIRE_FALSE(cv::CollectedTriggersHeld());
  for (const Address item : many.items) {
    engine.memory.Write<uint8_t>(item + PickupEngine::kTriggerState, 0);
    Triggers().profile[Triggers().area.at(item)] = Triggers().hidden;
  }
  ReloadBlocks() = persisted;

  CHECK(cv::CollectedTriggersHeld());
  CHECK_EQ(SetCollected(std::span(many.placements).first(1)), cv::CollectedTriggers::kSettled);
  CHECK_EQ(TriggerCalls(), std::vector<std::string>(26, "ActivateAndUpdateOverlaps"));
  for (const Address item : std::span(many.items).subspan(1)) {
    CHECK_EQ(PickupEngine::TriggerState(item), 1);
    CHECK(PickupEngine::Shape(item, Triggers().active));
  }
  test::OnGameThread(cv::ReleaseCollectedTriggers);
  CHECK_EQ(PickupEngine::TriggerState(engine.trigger), 1);
  CHECK_FALSE(cv::CollectedTriggersHeld());
}

TEST_CASE("a trigger the four-slot DLL hid is shown by this one after the reload") {
  PickupEngine engine;
  engine.UseTriggerEvents();
  UseReloadState();
  // As the earlier DLL left the Coin: Hidden, NoCollision, recorded in its block.
  engine.memory.Write<uint8_t>(engine.trigger + PickupEngine::kTriggerState, 0);
  Triggers().profile[Triggers().area.at(engine.trigger)] = Triggers().hidden;
  FourSlotBlock records{};
  records.at(2) = {.slot = ue::ObjectIndex(ue::Object(engine.trigger)), .actor = engine.trigger};
  SetFourSlotRecords(records);

  REQUIRE(cv::CollectedTriggersHeld());
  SUBCASE("still listed: kept hidden, not hidden twice") {
    CHECK_EQ(SetCollected(std::span(kCoinAndChest).first(1)), cv::CollectedTriggers::kSettled);
    CHECK(TriggerCalls().empty());
    CHECK_EQ(PickupEngine::TriggerState(engine.trigger), 0);
    CHECK_EQ(SetCollected({}), cv::CollectedTriggers::kSettled);
  }
  SUBCASE("no longer listed") { CHECK_EQ(SetCollected({}), cv::CollectedTriggers::kSettled); }
  CHECK_EQ(TriggerCalls(), std::vector<std::string>{"ActivateAndUpdateOverlaps"});
  CHECK_EQ(PickupEngine::TriggerState(engine.trigger), 1);
  CHECK_FALSE(cv::CollectedTriggersHeld());
  CHECK_EQ(FourSlotRecords().at(2).actor, 0);
}

TEST_CASE("a show that doesn't read back keeps its record, and a later load shows the trigger") {
  PickupEngine engine;
  engine.UseTriggerEvents();
  UseReloadState();
  REQUIRE_EQ(SetCollected(std::span(kCoinAndChest).first(1)), cv::CollectedTriggers::kSettled);
  REQUIRE_EQ(TriggerCalls(), std::vector<std::string>{"SetState"});

  // The unload's show fails: the Coin stays Hidden, and its record stays in the host's block.
  Triggers().refuse_activate = true;
  test::OnGameThread(cv::ReleaseCollectedTriggers);
  CHECK_EQ(TriggerCalls(), std::vector<std::string>{"ActivateAndUpdateOverlaps"});
  CHECK_EQ(PickupEngine::TriggerState(engine.trigger), 0);
  CHECK(cv::CollectedTriggersHeld());
  CHECK_EQ(FourSlotRecords().at(0).actor, engine.trigger);

  // The next load starts with only that block, and shows the Coin once the game lets it.
  const std::map<std::string, std::vector<std::byte>> persisted = ReloadBlocks();
  UseReloadState();
  ReloadBlocks() = persisted;
  Triggers().refuse_activate = false;
  CHECK(cv::CollectedTriggersHeld());
  CHECK_EQ(SetCollected({}), cv::CollectedTriggers::kSettled);
  CHECK_EQ(TriggerCalls(), std::vector<std::string>{"ActivateAndUpdateOverlaps"});
  CHECK_EQ(PickupEngine::TriggerState(engine.trigger), 1);
  CHECK(PickupEngine::Shape(engine.trigger, Triggers().active));
  CHECK_FALSE(cv::CollectedTriggersHeld());
}

int HeldRecords() {
  return static_cast<int>(std::ranges::count_if(
      FourSlotRecords(), [](const FourSlotRecord& record) { return record.actor != 0; }));
}

// Still in its slot, but loading (RF_NeedLoad) or being destroyed (RF_BeginDestroyed, 0x8000):
// the load guard keeps it from being read (research/engine.md, "Load guard").
constexpr std::array kBusyFlags{FakeEngine::kRfNeedLoad, int32_t{0x8000}};

TEST_CASE("a busy hidden trigger keeps its record and is shown once it can be read") {
  for (const int32_t busy : kBusyFlags) {
    CAPTURE(busy);
    PickupEngine engine;
    engine.UseTriggerEvents();
    UseReloadState();
    REQUIRE_EQ(SetCollected(std::span(kCoinAndChest).first(1)), cv::CollectedTriggers::kSettled);
    REQUIRE_EQ(TriggerCalls(), std::vector<std::string>{"SetState"});
    const Address flags = engine.trigger + FakeEngine::kObjectFlags;
    engine.memory.Write<int32_t>(flags, busy);

    CHECK_EQ(SetCollected({}), cv::CollectedTriggers::kRetry);
    test::OnGameThread(cv::ReleaseCollectedTriggers);  // the unload keeps it for the next load
    CHECK(TriggerCalls().empty());
    CHECK_EQ(HeldRecords(), 1);

    engine.memory.Write<int32_t>(flags, 0);
    CHECK_EQ(SetCollected({}), cv::CollectedTriggers::kSettled);
    CHECK_EQ(TriggerCalls(), std::vector<std::string>{"ActivateAndUpdateOverlaps"});
    CHECK_EQ(PickupEngine::TriggerState(engine.trigger), 1);
    CHECK_FALSE(cv::CollectedTriggersHeld());
  }
}

TEST_CASE("a busy hidden trigger still listed is neither hidden again nor recorded twice") {
  for (const int32_t busy : kBusyFlags) {
    CAPTURE(busy);
    PickupEngine engine;
    engine.UseTriggerEvents();
    UseReloadState();
    const auto coin = std::span(kCoinAndChest).first(1);
    REQUIRE_EQ(SetCollected(coin), cv::CollectedTriggers::kSettled);
    REQUIRE_EQ(TriggerCalls(), std::vector<std::string>{"SetState"});
    const Address flags = engine.trigger + FakeEngine::kObjectFlags;
    engine.memory.Write<int32_t>(flags, busy);

    CHECK_EQ(SetCollected(coin), cv::CollectedTriggers::kRetry);
    engine.memory.Write<int32_t>(flags, 0);
    CHECK_EQ(SetCollected(coin), cv::CollectedTriggers::kSettled);
    CHECK(TriggerCalls().empty());
    CHECK_EQ(PickupEngine::TriggerState(engine.trigger), 0);
    CHECK_EQ(HeldRecords(), 1);
  }
}

TEST_CASE("a failed show still lets a new placement be hidden, and both records recover") {
  PickupEngine engine;
  engine.UseTriggerEvents();
  UseReloadState();
  const std::array<cv::CollectedPlacement, 2> items{
      {kCoinAndChest[0], {.level = "St02_Underpass_GameBP", .actor = "FieldTrigger_Item_C12"}}};
  REQUIRE_EQ(SetCollected(items), cv::CollectedTriggers::kSettled);
  REQUIRE_EQ(TriggerCalls(), std::vector<std::string>(2, "SetState"));

  // Neither item is listed now: the Coin's show is refused and the other item is busy. The chest
  // is newly collected.
  Triggers().refuse_activate = true;
  const Address flags = engine.other_trigger + FakeEngine::kObjectFlags;
  engine.memory.Write<int32_t>(flags, FakeEngine::kRfNeedLoad);
  const auto chest = std::span(kCoinAndChest).last(1);
  CHECK_FALSE(SetCollected(chest));
  CHECK_EQ(TriggerCalls(), std::vector<std::string>{"ActivateAndUpdateOverlaps", "SetState"});
  CHECK_EQ(PickupEngine::TriggerState(engine.chest), 0);
  CHECK_EQ(PickupEngine::TriggerState(engine.trigger), 0);
  CHECK_EQ(HeldRecords(), 3);

  // The next attempt, with the show allowed and the item readable, finishes both.
  Triggers().refuse_activate = false;
  engine.memory.Write<int32_t>(flags, 0);
  CHECK_EQ(SetCollected(chest), cv::CollectedTriggers::kSettled);
  CHECK_EQ(TriggerCalls(), std::vector<std::string>(2, "ActivateAndUpdateOverlaps"));
  CHECK_EQ(PickupEngine::TriggerState(engine.trigger), 1);
  CHECK_EQ(PickupEngine::TriggerState(engine.other_trigger), 1);
  CHECK_EQ(PickupEngine::TriggerState(engine.chest), 0);
  CHECK_EQ(HeldRecords(), 1);
}

TEST_CASE("a hidden trigger whose slot holds another object, or none, is dropped untouched") {
  for (const bool replaced : {true, false}) {
    CAPTURE(replaced);
    PickupEngine engine;
    engine.UseTriggerEvents();
    UseReloadState();
    // Its record names another object's slot, or one past the end of the array.
    const int slot = replaced ? ue::ObjectIndex(ue::Object(engine.other_trigger)) : 1'000'000;
    FourSlotBlock records{};
    records.at(0) = {.slot = slot, .actor = engine.trigger};
    SetFourSlotRecords(records);
    engine.memory.Write<uint8_t>(engine.trigger + PickupEngine::kTriggerState, 0);
    Triggers().profile[Triggers().area.at(engine.trigger)] = Triggers().hidden;

    CHECK_EQ(SetCollected({}), cv::CollectedTriggers::kSettled);
    CHECK(TriggerCalls().empty());
    CHECK_EQ(PickupEngine::TriggerState(engine.trigger), 0);
    CHECK_FALSE(cv::CollectedTriggersHeld());
  }
}

TEST_CASE("the first four hidden triggers stay where the four-slot DLL reads them") {
  PickupEngine engine;
  engine.UseTriggerEvents();
  UseReloadState();
  const ManyGroundItems many(engine);
  const auto five = std::span(many.placements).first(5);

  REQUIRE_EQ(SetCollected(five), cv::CollectedTriggers::kSettled);
  // A downgrade's DLL shows these four as its own; the fifth it leaves as the game has it.
  std::vector<Address> recorded;
  for (const FourSlotRecord& record : FourSlotRecords()) {
    CHECK_EQ(record.slot, ue::ObjectIndex(ue::Object(record.actor)));
    recorded.push_back(record.actor);
  }
  std::ranges::sort(recorded);
  std::vector<Address> first_four(many.items.begin(), many.items.begin() + 4);
  std::ranges::sort(first_four);
  CHECK_EQ(recorded, first_four);

  test::OnGameThread(cv::ReleaseCollectedTriggers);
  for (const Address item : std::span(many.items).first(5)) {
    CHECK_EQ(PickupEngine::TriggerState(item), 1);
  }
  for (const FourSlotRecord& record : FourSlotRecords()) CHECK_EQ(record.actor, 0);
  CHECK_FALSE(cv::CollectedTriggersHeld());
}

}  // namespace
}  // namespace cvap

namespace cvap {
namespace {

std::vector<cv::PickupEvidence>& Evidence() {
  static std::vector<cv::PickupEvidence> evidence;
  return evidence;
}
std::vector<cv::ItemGained>& Gains() {
  static std::vector<cv::ItemGained> gains;
  return gains;
}
void ReceiveEvidence(ue::GameThread /*game_thread*/, const cv::Event& event) {
  if (const auto* pickup = std::get_if<cv::PickupEvidence>(&event.data)) {
    Evidence().push_back(*pickup);
  } else if (const auto* gain = std::get_if<cv::ItemGained>(&event.data)) {
    Gains().push_back(*gain);
  }
}

struct EvidenceLog {
  EvidenceLog() {
    Evidence().clear();
    Gains().clear();
    cv::Subscribe(&ReceiveEvidence);
  }
  EvidenceLog(const EvidenceLog&) = delete;
  EvidenceLog& operator=(const EvidenceLog&) = delete;
  EvidenceLog(EvidenceLog&&) = delete;
  EvidenceLog& operator=(EvidenceLog&&) = delete;
  ~EvidenceLog() { cv::Unsubscribe(&ReceiveEvidence); }
};

void Rules(std::initializer_list<cv::GroundRule> rules) {
  test::OnGameThread([&](ue::GameThread game_thread) {
    cv::SetGroundRules(game_thread, std::vector<cv::GroundRule>(rules));
  });
}

constexpr cv::GroundRule kReplaceCoin{.level = "St02_Underpass_GameBP",
                                      .actor = "FieldTrigger_Item_C11_12",
                                      .award = cv::GroundAward::kReplace,
                                      .reason = {}};

}  // namespace

TEST_CASE("a replaced placement's release withholds its own gain and proves it by the hold") {
  PickupEngine e;
  const Journal journal;
  const EvidenceLog log;
  Rules({kReplaceCoin});
  test::SetTick(185);
  e.ReleaseGiving(e.trigger);
  // The game ran its release, and its gain got no article.
  CHECK_EQ(Natives().inputs, std::vector<uint8_t>{1});
  REQUIRE_EQ(Natives().gains.size(), 1);
  CHECK_EQ(Natives().gains.front(), std::pair<Address, int32_t>{0, 0});
  Tick(186);
  // The input alone is no evidence.
  CHECK(Evidence().empty());
  CHECK(Gains().empty());

  test::SetTick(219);
  e.Save(e.hold, u"State");
  Tick(220);
  Tick(221);
  REQUIRE_EQ(Evidence().size(), 1);
  CHECK_EQ(Evidence().front().actor, "FieldTrigger_Item_C11_12");
  CHECK_FALSE(Evidence().front().gained);
  CHECK(Evidence().front().held);
  CHECK(Evidence().front().persistent);
  REQUIRE_EQ(Received().size(), 1);
  CHECK_FALSE(std::get<cv::LocationTaken>(Received().front().data).gained);
}

TEST_CASE("only the replaced release's own gain is withheld") {
  PickupEngine e;
  const EvidenceLog log;
  Rules({kReplaceCoin});
  test::SetTick(185);
  // Another placement with the same article, and a grant after the release returned, keep it.
  e.ReleaseGiving(e.other_trigger);
  e.Release(e.trigger);
  e.Give(e.trigger);
  REQUIRE_EQ(Natives().gains.size(), 2);
  CHECK_EQ(Natives().gains[0], std::pair<Address, int32_t>{e.article, 1});
  CHECK_EQ(Natives().gains[1], std::pair<Address, int32_t>{e.article, 1});

  // A second gain inside the same release is not the placement's.
  Natives().during_release = [&] {
    e.Give(e.trigger);
    e.Give(e.trigger);
  };
  e.Release(e.trigger);
  Natives().during_release = nullptr;
  REQUIRE_EQ(Natives().gains.size(), 4);
  CHECK_EQ(Natives().gains[2], std::pair<Address, int32_t>{0, 0});
  CHECK_EQ(Natives().gains[3], std::pair<Address, int32_t>{e.article, 1});
  Tick(186);
}

TEST_CASE("a call on another thread doesn't end a replaced release's withholding") {
  PickupEngine e;
  Rules({kReplaceCoin});
  test::SetTick(185);
  Natives().during_release = [&] {
    // Another thread's press on the same trigger, inside the release, then the release's gain.
    std::thread([&] { e.Release(e.trigger, FieldTriggerInputType{0}); }).join();
    e.Give(e.trigger);
  };
  e.Release(e.trigger);
  Natives().during_release = nullptr;
  REQUIRE_EQ(Natives().gains.size(), 1);
  CHECK_EQ(Natives().gains.front(), std::pair<Address, int32_t>{0, 0});
  Tick(186);
}

TEST_CASE("a refused placement's release becomes the game's cancel and leaves no evidence") {
  const PickupEngine e;
  const Journal journal;
  const EvidenceLog log;
  Rules({{.level = "St02_Underpass_GameBP",
          .actor = "FieldTrigger_Item_C11_12",
          .award = cv::GroundAward::kRefuse,
          .reason = u"unavailable"}});
  test::SetTick(185);
  e.Release(e.trigger);
  CHECK_EQ(Natives().inputs, std::vector<uint8_t>{3});
  for (uint64_t tick = 186; tick < 500; ++tick) Tick(tick);
  CHECK(Evidence().empty());
  CHECK(Received().empty());
}

namespace {

// How many lines the fake host logged that start with `prefix`.
std::ptrdiff_t LoggedLines(std::string_view prefix) {
  return std::ranges::count_if(test::Logged(),
                               [&](const std::string& line) { return line.starts_with(prefix); });
}

// How many calls the timing named `name` counted.
uint64_t Counted(std::string_view name) {
  for (const timing::Named& named : timing::Registered()) {
    if (named.name == name) return named.timing->Peek().count;
  }
  return 0;
}

constexpr cv::GroundRule kRefuseCoin{.level = "St02_Underpass_GameBP",
                                     .actor = "FieldTrigger_Item_C11_12",
                                     .award = cv::GroundAward::kRefuse,
                                     .reason = u"unavailable"};

// The 27 ground placements counted in research/checks-rcu.md, with synthetic neighbors.
// The first rule matches the other trigger's name but belongs to another level.
void FullGroundRules(cv::GroundRule last) {
  constexpr std::array<std::string_view, 25> kNames{"A", "B", "C", "D", "E", "F", "G", "H", "I",
                                                    "J", "K", "L", "M", "N", "O", "P", "Q", "R",
                                                    "S", "T", "U", "V", "W", "X", "Y"};
  std::array<cv::GroundRule, 27> rules{};
  rules.front() = {.level = "St03_Other_GameBP",
                   .actor = "FieldTrigger_Item_C12",
                   .award = cv::GroundAward::kRefuse,
                   .reason = {}};
  std::ranges::transform(kNames, rules.begin() + 1, [](std::string_view name) {
    return cv::GroundRule{.level = kReplaceCoin.level,
                          .actor = name,
                          .award = cv::GroundAward::kRefuse,
                          .reason = {}};
  });
  rules.back() = last;
  test::OnGameThread([&](ue::GameThread game_thread) { cv::SetGroundRules(game_thread, rules); });
}

}  // namespace

TEST_CASE("the last Underground ground rule withholds only its own award") {
  PickupEngine e;
  const EvidenceLog log;
  FullGroundRules(kReplaceCoin);
  test::SetTick(185);

  // Exercise more distinct matches than the preview name cache can retain.
  for (const char* actor : {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K"}) {
    e.memory.Write<int32_t>(e.trigger + FakeEngine::kObjectName, e.fake.Name(actor));
    e.Release(e.trigger);
  }
  CHECK_EQ(Natives().inputs, std::vector<uint8_t>(11, 3));

  e.memory.Write<int32_t>(e.trigger + FakeEngine::kObjectName,
                          e.fake.Name("FieldTrigger_Item_C11_12"));
  e.ReleaseGiving(e.trigger);
  REQUIRE_EQ(Natives().gains.size(), 1);
  CHECK_EQ(Natives().gains.back(), std::pair<Address, int32_t>{0, 0});

  Tick(186);
  test::SetTick(187);
  e.Save(e.hold, u"State");
  Tick(188);
  Tick(189);
  REQUIRE_EQ(Evidence().size(), 1);
  const auto& pickup = Evidence().front();
  CHECK_EQ(pickup.actor, "FieldTrigger_Item_C11_12");
  CHECK(pickup.held);
  CHECK(pickup.persistent);
  CHECK_FALSE(pickup.gained);

  e.ReleaseGiving(e.other_trigger);
  REQUIRE_EQ(Natives().gains.size(), 2);
  CHECK_EQ(Natives().gains.back(), std::pair<Address, int32_t>{e.article, 1});
}

TEST_CASE("the last Underground ground rule refuses only until the next shorter list") {
  PickupEngine e;
  FullGroundRules(kRefuseCoin);

  test::SetTick(185);
  e.ReleaseGiving(e.trigger);
  CHECK_EQ(Natives().inputs, std::vector<uint8_t>{3});
  CHECK(Natives().gains.empty());

  Tick(186);
  Rules({{.level = kReplaceCoin.level,
          .actor = "FieldTrigger_Item_C12",
          .award = cv::GroundAward::kRefuse,
          .reason = {}}});
  test::SetTick(187);
  e.ReleaseGiving(e.trigger);
  e.ReleaseGiving(e.other_trigger);
  CHECK_EQ(Natives().inputs, std::vector<uint8_t>{3, 1, 3});
  REQUIRE_EQ(Natives().gains.size(), 1);
  CHECK_EQ(Natives().gains.front(), std::pair<Address, int32_t>{e.article, 1});
}

// The game's popup answers false whether or not it set the text (research/native-ui.md, "Popup
// message"), so no answer is a reason to try again; in the tests the call fails, which the mod
// logs. Either way the notice is tried once, while the pickup's prompt is still up.
TEST_CASE("a refusal's notice is tried once, the tick after the release") {
  const PickupEngine e;
  Rules({kRefuseCoin});
  test::Logged().clear();
  test::SetTick(185);
  e.Release(e.trigger);
  Tick(186);
  CHECK_EQ(LoggedLines("error: pickups: the refusal notice failed"), 1);
  for (uint64_t tick = 187; tick < 500; ++tick) Tick(tick);
  CHECK_EQ(LoggedLines("error: pickups: the refusal notice failed"), 1);

  // A second refusal is told again, once.
  test::SetTick(500);
  e.Release(e.trigger);
  for (uint64_t tick = 501; tick < 800; ++tick) Tick(tick);
  CHECK_EQ(LoggedLines("error: pickups: the refusal notice failed"), 2);
  CHECK_EQ(LoggedLines("info: pickups: refused the pickup of FieldTrigger_Item_C11_12"), 2);
}

TEST_CASE("the release benchmark refuses its own placement and leaves the hook as it was") {
  const PickupEngine e;
  Rules({kRefuseCoin});
  const std::string hook = "hook FieldTriggerItemBase:ProcessInputButtonEvent, ";
  const std::array<std::string, 3> names = {hook + "releases against randomized rules",
                                            hook + "refusals, names compared in place",
                                            hook + "refusals, names found before"};
  std::array<uint64_t, 3> before{};
  std::ranges::transform(names, before.begin(), Counted);
  test::Logged().clear();
  test::OnGameThread([](ue::GameThread game_thread) {
    const Result<void> called = cv::CallPickupReleaseIdle(game_thread, 5);
    CHECK_MESSAGE(called.has_value(), (called ? "" : called.error().message));
  });
  for (std::size_t i = 0; i < names.size(); ++i) CHECK_EQ(Counted(names.at(i)) - before.at(i), 5);
  CHECK(Natives().inputs.empty());  // the game's release never ran

  // The benchmark's refusals left nothing to log or show, and the room's rule still holds.
  test::SetTick(185);
  Tick(186);
  CHECK(test::Logged().empty());
  e.Release(e.trigger);
  CHECK_EQ(Natives().inputs, std::vector<uint8_t>{3});
  Tick(187);
  CHECK_EQ(LoggedLines("info: pickups: refused the pickup of FieldTrigger_Item_C11_12"), 1);
  CHECK_EQ(LoggedLines("error: pickups: the refusal notice failed"), 1);
}

TEST_CASE("the chest input benchmark accepts its own release and leaves the hook as it was") {
  PickupEngine e;
  const Journal journal;
  e.SetFlow(e.field_name);
  Tick(101);
  Replace(kFirstChest);
  const Address contents = e.AddContents();
  // The player's release is accepted before the benchmark runs, and opens after it.
  e.SetChestState(0);
  e.ReleaseChest();
  ChestInputs().clear();
  const std::string name =
      "hook ItemChestBase:ProcessInputButtonEvent, accepted releases, names compared in place";
  const uint64_t before = Counted(name);
  test::OnGameThread([](ue::GameThread game_thread) {
    const Result<void> called = cv::CallChestInputIdle(game_thread, 5);
    CHECK_MESSAGE(called.has_value(), (called ? "" : called.error().message));
  });
  CHECK_EQ(Counted(name) - before, 5);
  CHECK(ChestInputs().empty());  // the game's input never ran

  Awarded().clear();
  e.OpenReleased(110, [&] {
    e.Press(contents, kForce);
    CallAward(e.player, e.chest_article);
  });
  CHECK(Awarded().empty());
  Tick(111);
  Tick(112);
  CHECK(OnlyOpening().award_withheld);
}

TEST_CASE("a randomized placement's forced finish reaches the game as its cancel") {
  const PickupEngine e;
  const FieldTriggerInputType force{4};
  Rules({{.level = "St02_Underpass_GameBP",
          .actor = "FieldTrigger_Item_C11_12",
          .award = cv::GroundAward::kRefuse,
          .reason = u"unavailable"}});
  test::SetTick(185);
  e.Release(e.trigger, force);
  CHECK_EQ(Natives().inputs, std::vector<uint8_t>{3});
  Tick(186);

  // Where Force gives isn't known, so a replaced placement's Force is cancelled, its release
  // still decides, and another trigger's Force stays the game's.
  Rules({kReplaceCoin});
  Natives().inputs.clear();
  test::Logged().clear();
  test::SetTick(187);
  e.Release(e.trigger, force);
  e.Release(e.trigger);
  e.Release(e.other_trigger, force);
  CHECK_EQ(Natives().inputs, std::vector<uint8_t>{3, 1, 4});
  Tick(188);
  CHECK_EQ(LoggedLines("info: pickups: refused the pickup of FieldTrigger_Item_C11_12"), 0);
}

TEST_CASE("a placement is matched by its engine name, its number and its level") {
  PickupEngine e;
  // The engine keeps FieldTrigger_Item_C11_12 as FieldTrigger_Item_C11 with Number 13.
  e.memory.Write<int32_t>(e.trigger + FakeEngine::kObjectName,
                          e.fake.Name("FieldTrigger_Item_C11"));
  e.memory.Write<int32_t>(e.trigger + FakeEngine::kObjectName + 4, 13);
  Rules({kReplaceCoin});
  test::SetTick(185);
  e.ReleaseGiving(e.trigger);
  // Once the Coin's name is found, another trigger isn't it, and the Coin still is.
  e.ReleaseGiving(e.other_trigger);
  e.ReleaseGiving(e.trigger);
  REQUIRE_EQ(Natives().gains.size(), 3);
  CHECK_EQ(Natives().gains[0], std::pair<Address, int32_t>{0, 0});
  CHECK_EQ(Natives().gains[1], std::pair<Address, int32_t>{e.article, 1});
  CHECK_EQ(Natives().gains[2], std::pair<Address, int32_t>{0, 0});
  Tick(186);

  // After a load the names are found again: here the same text under another engine name.
  e.memory.Write<int32_t>(e.trigger + FakeEngine::kObjectName,
                          e.fake.Name("FieldTrigger_Item_C11_12"));
  e.memory.Write<int32_t>(e.trigger + FakeEngine::kObjectName + 4, 0);
  test::OnGameThread([](ue::GameThread game_thread) {
    cv::Emit(game_thread, {.tick = 186, .data = cv::SaveLoaded{.via = {}}});
  });
  Rules({kReplaceCoin});
  test::SetTick(186);
  e.ReleaseGiving(e.trigger);
  REQUIRE_EQ(Natives().gains.size(), 4);
  CHECK_EQ(Natives().gains[3], std::pair<Address, int32_t>{0, 0});
  Tick(187);

  // The same actor name in another level is another placement.
  e.memory.Write<int32_t>(e.world + FakeEngine::kObjectName, e.fake.Name("St03_Other_GameBP"));
  test::OnGameThread([](ue::GameThread game_thread) {
    cv::Emit(game_thread, {.tick = 188, .data = cv::SaveLoaded{.via = {}}});
  });
  Rules({kReplaceCoin});
  test::SetTick(188);
  e.ReleaseGiving(e.trigger);
  REQUIRE_EQ(Natives().gains.size(), 5);
  CHECK_EQ(Natives().gains[4], std::pair<Address, int32_t>{e.article, 1});
  Tick(189);
}

TEST_CASE("a pickup whose name can't be read is refused while a placement is randomized") {
  PickupEngine e;
  e.memory.Write<int32_t>(e.trigger + FakeEngine::kObjectName, 100000);
  Rules({kReplaceCoin});
  test::SetTick(185);
  e.Release(e.trigger);
  CHECK_EQ(Natives().inputs, std::vector<uint8_t>{3});
  Tick(186);

  // With every placement vanilla, nothing is compared, so nothing is refused.
  Rules({{.level = kReplaceCoin.level,
          .actor = kReplaceCoin.actor,
          .award = cv::GroundAward::kVanilla,
          .reason = {}}});
  test::SetTick(187);
  e.Release(e.trigger);
  CHECK_EQ(Natives().inputs, std::vector<uint8_t>{3, 1});
  Tick(188);
}

TEST_CASE("a save load clears the rules, so a stale character's placement is vanilla") {
  PickupEngine e;
  Rules({kReplaceCoin});
  test::OnGameThread([](ue::GameThread game_thread) {
    cv::Emit(game_thread, {.tick = 150, .data = cv::SaveLoaded{.via = {}}});
  });
  test::SetTick(185);
  e.ReleaseGiving(e.trigger);
  REQUIRE_EQ(Natives().gains.size(), 1);
  CHECK_EQ(Natives().gains.front(), std::pair<Address, int32_t>{e.article, 1});
  Tick(186);
}

// The boss event of the one reward call a test makes.
static const cv::BossRewards& OnlyBossRewards() {
  REQUIRE_EQ(Received().size(), 1);
  return std::get<cv::BossRewards>(Received().front().data);
}

TEST_CASE("Oliver's host award to the player is withheld once, inside his final-phase call") {
  PickupEngine e;
  const Journal journal;
  Awarded().clear();
  e.SetFlow(e.field_name);
  Tick(101);
  ReplaceBoss(kOliver);

  // The row's award is withheld; a second identical award and the co-op row's stay the game's.
  e.GainBossRewards(120, [&] {
    CallAward(e.player, e.hammer);
    CallAward(e.player, e.hammer);
    CallAward(e.player, e.oath);
  });
  REQUIRE_EQ(Awarded().size(), 2);
  CHECK_EQ(memory::AddressOf(Awarded()[0].article), e.hammer);
  CHECK_EQ(memory::AddressOf(Awarded()[1].article), e.oath);
  Tick(121);
  const cv::BossRewards& rewards = OnlyBossRewards();
  CHECK(rewards.award_withheld);
  CHECK_EQ(rewards.defeat_symbol, "Boss_St02");
  CHECK_EQ(rewards.phase, 1);

  // The same award after the call, as the mod's own grant or another source would make it, is
  // given.
  Awarded().clear();
  CallAward(e.player, e.hammer);
  CHECK_EQ(Awarded().size(), 1);
}

TEST_CASE("Oliver keeps the check before the next tick even if another reward call follows") {
  PickupEngine e;
  const Journal journal;
  e.SetFlow(e.field_name);
  Tick(101);
  static int kept;
  kept = 0;
  auto rule = kOliver;
  rule.keep_check = [](ue::GameThread) noexcept {
    ++kept;
    return true;
  };
  ReplaceBoss(rule);
  e.GainBossRewards(120, [&] {
    CallAward(e.player, e.hammer);
    CHECK_EQ(kept, 1);
    e.GainBossRewards(120, [] {});
  });
  Tick(121);
  REQUIRE_EQ(Received().size(), 2);
  CHECK(std::get<cv::BossRewards>(Received().front().data).award_withheld);
  CHECK_EQ(kept, 1);
}

TEST_CASE("a withheld boss award keeps its evidence when the phase changes before its job") {
  PickupEngine e;
  const Journal journal;
  e.SetFlow(e.field_name);
  Tick(101);
  ReplaceBoss(kOliver);
  e.GainBossRewards(120, [&] { CallAward(e.player, e.hammer); });
  LastPhase() = false;
  e.memory.Write<uint8_t>(e.boss_area + 0x28, 3);
  Tick(121);
  CHECK(OnlyBossRewards().award_withheld);
  CHECK_EQ(OnlyBossRewards().phase, 1);
}

TEST_CASE("a boss award stays the game's unless it is the rule's row to the local player") {
  PickupEngine e;
  const Journal journal;
  Awarded().clear();
  e.SetFlow(e.field_name);
  Tick(101);
  ReplaceBoss(kOliver);
  const auto awards = [&](const std::function<void()>& during) {
    e.GainBossRewards(130, during);
    Tick(131);
    return Awarded().size();
  };
  const auto own_award = [&] { CallAward(e.player, e.hammer); };

  SUBCASE("the character can no longer keep this check") {
    auto rule = kOliver;
    rule.keep_check = [](ue::GameThread) noexcept { return false; };
    ReplaceBoss(rule);
    CHECK_EQ(awards(own_award), 1);
    CHECK_FALSE(OnlyBossRewards().award_withheld);
  }
  SUBCASE("no rule") {
    ReplaceBoss(std::nullopt);
    CHECK_EQ(awards(own_award), 1);
    CHECK_FALSE(OnlyBossRewards().award_withheld);
  }
  SUBCASE("another arena's defeat symbol") {
    e.SetString(e.boss_area + 0x38, u"Boss_St02_Sub1");
    CHECK_EQ(awards(own_award), 1);
    CHECK_FALSE(OnlyBossRewards().award_withheld);
  }
  SUBCASE("another count in the row") {
    e.SetRows({{e.hammer, 2}});
    CHECK_EQ(awards([&] { CallAward(e.player, e.hammer, 2); }), 1);
  }
  SUBCASE("a second host row") {
    e.SetRows({{e.hammer, 1}, {e.oath, 1}});
    CHECK_EQ(awards(own_award), 1);
  }
  SUBCASE("another recipient") {
    const Address other = e.fake.AddObject("BP_Player_C_1", e.human_class, e.level);
    CHECK_EQ(awards([&] { CallAward(other, e.hammer); }), 1);
  }
  SUBCASE("another article") {
    CHECK_EQ(awards([&] { CallAward(e.player, e.oath); }), 1);
  }
  SUBCASE("an award before the final phase, as bGetAchievementAtPhase1End gives one") {
    LastPhase() = false;
    CHECK_EQ(awards(own_award), 1);
    CHECK(Received().empty());
  }
  SUBCASE("a call that makes no award arms nothing after it") {
    CHECK_EQ(awards([] {}), 0);
    CHECK_FALSE(OnlyBossRewards().award_withheld);
    CallAward(e.player, e.hammer);
    CHECK_EQ(Awarded().size(), 1);
  }
}

}  // namespace cvap
