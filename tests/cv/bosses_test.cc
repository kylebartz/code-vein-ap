// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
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
#include "support/fake_host.h"
#include "support/fake_memory.h"
#include "ue/fake_engine.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap {

namespace {

using memory::Address;
using test::FakeEngine;

// The compact fake's offsets differ from the executable's. The values come from
// EBossAreaPhase and the comparison in BossAreaBase:IsLastPhase (research/bosses.md).
constexpr Address kPhaseOffset = 0x28;
constexpr uint8_t kPhase1 = 1;
constexpr uint8_t kPhase2 = 3;
constexpr uint32_t kNative = 0x400;
constexpr uint64_t kReturnParm = 0x480;

int originals = 0;
void MulticastGainRewards(void* /*area*/) { ++originals; }
void IsLastPhase(Address area, Address /*function*/, void* result) {
  *static_cast<bool*>(result) = memory::Read<uint8_t>(area + kPhaseOffset) == kPhase2;
}

using RewardFn = void (*)(void*);
Address Implementation() {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- a function as the game has it
  return reinterpret_cast<Address>(&MulticastGainRewards);
}

Result<Address> FindImplementation(std::string_view function, Address /*thunk*/, Address vtable) {
  if (function == "BossAreaBase:MulticastGainRewards" && vtable != 0) return Implementation();
  return Fail("no pattern");
}

struct BossEngine {
  test::FakeMemory memory;
  FakeEngine fake{memory};
  Address thunk = memory.Allocate(16);
  Address vtable = memory.Allocate(0x200);
  Address area_class = fake.MakeClass("BossAreaBase", fake.ObjectClass(), 0xA0);
  Address area_default =
      fake.AddObject("Default__BossAreaBase", area_class, 0, FakeEngine::kRfClassDefaultObject);
  Address reward = fake.MakeStruct("BossAreaReward", 0x40);
  Address cooperative = fake.MakeStruct("BossAreaCooperativePlayReward", 0x10);
  Address world = fake.AddObject("PDFixed25_Enemy", fake.ObjectClass(), fake.Package());
  Address level = fake.AddObject("PersistentLevel", fake.ObjectClass(), world);
  Address area = fake.AddObject("BP_BossArea3", area_class, level);

  BossEngine() {
    memory.Write<uint8_t>(thunk, 0xC3);
    memory.Write(area, vtable);
    memory.Write(area_default, vtable);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- a function as the game has it
    memory.Write(vtable + 0x1F8, reinterpret_cast<Address>(&IsLastPhase));
    AddFields();
    PopulateRewards();
    const Address phase = fake.AddFunction(area_class, "IsLastPhase", kNative, 1, 0, thunk);
    AddBool(phase, "ReturnValue", 0, kReturnParm);
    fake.AddFunction(area_class, "MulticastGainRewards", kNative, 0, 0xFFFF, thunk);

    ue::Globals globals = fake.Globals();
    globals.find_implementation = &FindImplementation;
    ue::SetGlobals(globals);
    test::UseFakeHost();
    test::AcceptHooks();
    test::OnGameThread([](ue::GameThread game_thread) { REQUIRE(cv::OnFirstTick(game_thread)); });
  }

  BossEngine(const BossEngine&) = delete;
  BossEngine& operator=(const BossEngine&) = delete;
  BossEngine(BossEngine&&) = delete;
  BossEngine& operator=(BossEngine&&) = delete;
  ~BossEngine() { cv::Stop(); }

  void AddBool(Address owner, std::string_view name, int32_t offset, uint64_t flags = 0) {
    const Address field =
        fake.AddProperty(owner, name, fake.PropertyClass("BoolProperty"), offset, 1, flags);
    memory.Write<uint8_t>(field + FakeEngine::kBoolFieldMask, 0xFF);
  }

  void AddList(std::string_view name, int32_t offset, Address type, int32_t stride) {
    const Address array =
        fake.AddProperty(area_class, name, fake.PropertyClass("ArrayProperty"), offset, 16);
    const Address row =
        fake.AddInnerProperty(array, name, fake.PropertyClass("StructProperty"), 0, stride);
    memory.Write(array + FakeEngine::kPropertyInner, row);
    memory.Write(row + FakeEngine::kPropertyInner, type);
  }

  void SetString(Address destination, std::u16string_view value) {
    const auto size = static_cast<int32_t>(value.size() + 1);
    const Address data = memory.Allocate(static_cast<std::size_t>(size) * sizeof(char16_t));
    for (std::size_t index = 0; index < value.size(); ++index) {
      memory.Write(data + (index * sizeof(char16_t)), value.at(index));
    }
    memory.Write(destination, data);
    memory.Write(destination + 8, size);
    memory.Write(destination + 12, size);
  }

  Address AddReward(Address destination, std::string_view article, int32_t count, int stride) {
    const Address row = memory.Allocate(static_cast<std::size_t>(stride));
    memory.Write(row, fake.AddObject(article, fake.ObjectClass(), fake.Package()));
    memory.Write(row + 8, count);
    memory.Write(destination, row);
    memory.Write(destination + 8, int32_t{1});
    memory.Write(destination + 12, int32_t{1});
    return row;
  }

  void PopulateRewards() {
    // Void District's two defeat symbols are authored in PDFixed25_Enemy. The list
    // entries differ in this fixture so exchanging any two lists changes the event.
    SetString(area + 0x38, u"Boss_PDFixed25_Main");
    SetString(area + 0x48, u"Boss_PDFixed25");
    const Address host = AddReward(area + 0x60, "DA_Item_BuildUp_EnhanceBc_10", 2, 0x40);
    memory.Write(host + 0x18, uint8_t{1});
    SetString(host + 0x20, u"TestRewardOnce");
    AddReward(area + 0x70, "DA_Item_BuildUp_EnhanceWeapon_4", 3, 0x40);
    AddReward(area + 0x80, "DA_Item_Other_EnhanceOath_2", 1, 0x10);
    AddReward(area + 0x90, "DA_TestGuestReward", 4, 0x10);
  }

  void AddFields() {
    constexpr std::array<std::pair<std::string_view, int64_t>, 4> kPhases = {{
        {"PrePhase1", 0},
        {"Phase1", kPhase1},
        {"PrePhase2", 2},
        {"Phase2", kPhase2},
    }};
    const Address phases = fake.MakeEnum("EBossAreaPhase", kPhases);
    const Address phase = fake.AddProperty(area_class, "CurrentPhase",
                                           fake.PropertyClass("ByteProperty"), kPhaseOffset, 1);
    memory.Write(phase + FakeEngine::kPropertyInner, phases);

    const Address object = fake.PropertyClass("ObjectProperty");
    const Address integer = fake.PropertyClass("IntProperty");
    const Address string = fake.PropertyClass("StrProperty");
    fake.AddProperty(area_class, "BossAreaId", fake.PropertyClass("NameProperty"), 0x30, 8);
    fake.AddProperty(area_class, "BossDefeatSymbol", string, 0x38, 16);
    fake.AddProperty(area_class, "AppendBossDefeatSymbol", string, 0x48, 16);
    AddBool(area_class, "bNotGoal", 0x58);
    AddBool(area_class, "bIsLastBoss", 0x59);
    // Read only by the development goto's arena guard (cv/approach.h).
    AddBool(area_class, "bIsActiveBossArea", 0x5A);
    AddBool(area_class, "bIsBossDefeated", 0x5B);
    AddList("BossAreaRewards", 0x60, reward, 0x40);
    AddList("BossAreaRewardsToGuest", 0x70, reward, 0x40);
    AddList("CooperativePlayRewardToHost", 0x80, cooperative, 0x10);
    AddList("CooperativePlayRewardToGuest", 0x90, cooperative, 0x10);
    fake.AddProperty(reward, "ItemArticle", object, 0, 8);
    fake.AddProperty(reward, "ItemCount", integer, 8, 4);
    AddBool(reward, "GainOnlyOnce", 0x18);
    fake.AddProperty(reward, "SymbolForGainOnlyOnce", string, 0x20, 16);
    fake.AddProperty(cooperative, "RewardArticle", object, 0, 8);
    fake.AddProperty(cooperative, "Count", integer, 8, 4);
  }
};

std::vector<cv::Event>& Received() {
  static std::vector<cv::Event> events;
  return events;
}

void Receive(ue::GameThread /*game_thread*/, const cv::Event& event) {
  Received().push_back(event);
}

RewardFn Detour() {
  for (const test::FakeHook& hook : test::Hooks()) {
    if (memory::AddressOf(hook.target) == Implementation()) {
      return memory::Function<RewardFn>(memory::AddressOf(hook.detour));
    }
  }
  return nullptr;
}

TEST_CASE("only a final-phase reward call produces a boss event") {
  BossEngine engine;
  const RewardFn detour = Detour();
  REQUIRE(detour != nullptr);
  cv::Subscribe(&Receive);

  engine.memory.Write(engine.area + kPhaseOffset, kPhase1);
  test::SetTick(100);
  detour(memory::Pointer(engine.area));
  test::OnGameThread(cv::OnEveryTick);
  test::RunJobs();
  CHECK_EQ(originals, 1);
  CHECK(Received().empty());

  test::SetTick(101);
  detour(memory::Pointer(engine.area));
  // A phase advance between the callback and the job can't turn phase 1 into phase 2.
  engine.memory.Write(engine.area + kPhaseOffset, kPhase2);
  test::OnGameThread(cv::OnEveryTick);
  test::RunJobs();
  CHECK_EQ(originals, 2);
  CHECK(Received().empty());

  test::SetTick(102);
  detour(memory::Pointer(engine.area));
  CHECK(Received().empty());
  test::SetTick(103);
  test::OnGameThread(cv::OnEveryTick);
  test::RunJobs();
  CHECK_EQ(originals, 3);

  REQUIRE_EQ(Received().size(), 1);
  CHECK_EQ(Received()[0].tick, 102);
  const auto& event = std::get<cv::BossRewards>(Received()[0].data);
  CHECK_EQ(event.actor, "BP_BossArea3");
  CHECK_EQ(event.level, "PDFixed25_Enemy");
  CHECK_EQ(event.defeat_symbol, "Boss_PDFixed25_Main");
  CHECK_EQ(event.append_defeat_symbol, "Boss_PDFixed25");
  CHECK_EQ(event.phase, 2);
  REQUIRE_EQ(event.host.size(), 1);
  CHECK_EQ(event.host[0].article, "DA_Item_BuildUp_EnhanceBc_10");
  CHECK_EQ(event.host[0].count, 2);
  CHECK(event.host[0].gain_only_once);
  CHECK_EQ(event.host[0].once_symbol, "TestRewardOnce");
  REQUIRE_EQ(event.guest.size(), 1);
  CHECK_EQ(event.guest[0].article, "DA_Item_BuildUp_EnhanceWeapon_4");
  CHECK_EQ(event.guest[0].count, 3);
  REQUIRE_EQ(event.co_op_host.size(), 1);
  CHECK_EQ(event.co_op_host[0].article, "DA_Item_Other_EnhanceOath_2");
  CHECK_EQ(event.co_op_host[0].count, 1);
  REQUIRE_EQ(event.co_op_guest.size(), 1);
  CHECK_EQ(event.co_op_guest[0].article, "DA_TestGuestReward");
  CHECK_EQ(event.co_op_guest[0].count, 4);

  cv::Unsubscribe(&Receive);
}

}  // namespace

}  // namespace cvap
