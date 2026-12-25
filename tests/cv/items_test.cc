// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/items.h"

#include <bit>
#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "doctest/doctest.h"

#include "base/error.h"
#include "base/memory.h"
#include "cv/cv.h"
#include "cv/events.h"
#include "cv/fake_game_thread.h"
#include "cv/flag_copy.h"
#include "support/fake_host.h"
#include "support/fake_memory.h"
#include "ue/containers.h"
#include "ue/fake_engine.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap {

namespace {

using memory::Address;
using test::FakeEngine;

// EPropertyFlags and EFunctionFlags (UE 4.18): CPF_Parm, CPF_ReturnParm; FUNC_Native.
constexpr uint64_t kParm = 0x80;
constexpr uint64_t kReturnParm = 0x480;
constexpr uint32_t kNative = 0x400;

// The implementation the game's C++ has: what the hook's original runs.
int implementation_ran = 0;
void RpcServerGainItemImplementation(void* /*component*/, void* /*article*/, int32_t /*count*/) {
  ++implementation_ran;
}
using GainItemFn = void (*)(void*, void*, int32_t);

// ItemComponent's vtable, which its default object starts with: the finder gives the
// implementation only for it, as build/ reads the entry from it.
Address item_vtable = 0;
Result<Address> FindImplementations(std::string_view function, Address /*thunk*/, Address vtable) {
  if (function != "ItemComponent:RPCServer_GainItem" || vtable != item_vtable) {
    return Fail("no pattern");
  }
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- a function as the game has it
  return reinterpret_cast<Address>(&RpcServerGainItemImplementation);
}

// research/engine.md's ItemComponent:RPCServer_GainItem(ItemArticle, ItemCount), a native member
// function, and Actor:GetComponentByClass; a pickup's objects as the game has them: the player's
// item component (BP_Player_C_0.Item) and the article, a data asset.
struct ItemEngine {
  test::FakeMemory memory;
  FakeEngine fake{memory};
  Address code = memory.Allocate(16);  // the thunk: a ret
  Address component_class = fake.MakeClass("ItemComponent", fake.ObjectClass());
  Address component_default = fake.AddObject("Default__ItemComponent", component_class, 0,
                                             FakeEngine::kRfClassDefaultObject);
  Address rpc_server_gain_item =
      fake.AddFunction(component_class, "RPCServer_GainItem", kNative, 12, 0xFFFF, code);
  Address actor = fake.MakeClass("Actor", fake.ObjectClass());
  Address get_component = fake.AddFunction(actor, "GetComponentByClass", kNative, 16, 8, code);
  Address level = fake.AddObject("PersistentLevel", fake.ObjectClass(), fake.Package());
  Address character = fake.AddObject("BP_Player_C_0", fake.ObjectClass(), level);
  Address component = fake.AddObject("Item", component_class, character);
  Address article =
      fake.AddObject("DA_Item_Expendables_NonEssential_9", fake.ObjectClass(), fake.Package());
  // A character the engine is destroying (pending kill) by the time the job runs.
  Address dying = fake.AddObject("BP_Player_C_1", fake.ObjectClass(), level);
  Address dying_component =
      fake.AddObject("Item", component_class, dying, 0, FakeEngine::kIfPendingKill);

  ItemEngine() {
    memory.Write<uint8_t>(code, 0xC3);
    item_vtable = memory.Allocate(16);
    memory.Write(component_default, item_vtable);
    ue::Globals globals = fake.Globals();
    globals.find_implementation = &FindImplementations;
    ue::SetGlobals(globals);
    test::UseFakeHost();
    const Address object = fake.PropertyClass("ObjectProperty");
    fake.AddProperty(rpc_server_gain_item, "ItemArticle", object, 0, 8, kParm);
    fake.AddProperty(rpc_server_gain_item, "ItemCount", fake.PropertyClass("IntProperty"), 8, 4,
                     kParm);
    fake.AddProperty(get_component, "ComponentClass", fake.PropertyClass("ClassProperty"), 0, 8,
                     kParm);
    fake.AddProperty(get_component, "ReturnValue", object, 8, 8, kReturnParm);
    const Address article_type = fake.MakeClass("ArticleBase", fake.ObjectClass(), 0x60);
    fake.AddProperty(article_type, "ArticleFlagSymbol", fake.PropertyClass("StrProperty"), 0x50,
                     16);
  }
};

std::vector<cv::Event>& Received() {
  static std::vector<cv::Event> received;
  return received;
}
void Receive(ue::GameThread /*game_thread*/, const cv::Event& event) {
  Received().push_back(event);
}

// The detour the fake host was given on the implementation.
GainItemFn Detour() {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- a function as the game has it
  const auto implementation = reinterpret_cast<Address>(&RpcServerGainItemImplementation);
  for (const test::FakeHook& hook : test::Hooks()) {
    if (memory::AddressOf(hook.target) == implementation) {
      return memory::Function<GainItemFn>(memory::AddressOf(hook.detour));
    }
  }
  FAIL("no hook on RPCServer_GainItem's implementation");
  return nullptr;
}

using LookupFn = void* (*)(void*, void*, void*);
test::FakeMemory* lookup_memory = nullptr;
ue::FName memory_name;

void* MemoryLookup(void* /*ui*/, void* out, void* /*article*/) {
  lookup_memory->Write(memory::AddressOf(out), memory_name);
  return out;
}

Result<Address> FindRestorationImplementations(std::string_view function, Address thunk,
                                               Address vtable) {
  if (function == "BCRestorationUIComponent:GetMemoryResidueName") {
    return std::bit_cast<Address>(&MemoryLookup);
  }
  return FindImplementations(function, thunk, vtable);
}

LookupFn LookupDetour() {
  for (const test::FakeHook& hook : test::Hooks()) {
    if (memory::AddressOf(hook.target) == std::bit_cast<Address>(&MemoryLookup)) {
      return memory::Function<LookupFn>(memory::AddressOf(hook.detour));
    }
  }
  FAIL("no hook on GetMemoryResidueName's implementation");
  return nullptr;
}

struct RestorationEngine : ItemEngine {
  Address ui_class = fake.MakeClass("BCRestorationUIComponent", fake.ObjectClass());
  Address ui = fake.AddObject("BCRestorationUIComponent", ui_class);
  Address out = memory.Allocate(sizeof(ue::FName));
  Address reward = fake.AddObject("DA_Item_BloodCrystal_CrystalNormal_243", fake.ObjectClass());

  RestorationEngine() {
    fake.AddObject("Default__BCRestorationUIComponent", ui_class, 0,
                   FakeEngine::kRfClassDefaultObject);
    const Address lookup = fake.AddFunction(ui_class, "GetMemoryResidueName", kNative, 16, 8, code);
    fake.AddProperty(lookup, "Vestige", fake.PropertyClass("ObjectProperty"), 0, 8, kParm);
    fake.AddProperty(lookup, "ReturnValue", fake.PropertyClass("NameProperty"), 8, 8, kReturnParm);
    ue::Globals globals = fake.Globals();
    globals.find_implementation = &FindRestorationImplementations;
    ue::SetGlobals(globals);
    lookup_memory = &memory;
    memory_name = {.index = fake.Name("Memory_e02430.Museum.PlayerStart")};
  }

  RestorationEngine(const RestorationEngine&) = delete;
  RestorationEngine& operator=(const RestorationEngine&) = delete;
  RestorationEngine(RestorationEngine&&) = delete;
  RestorationEngine& operator=(RestorationEngine&&) = delete;

  ~RestorationEngine() {
    cv::Unsubscribe(&Receive);
    cv::Stop();
    lookup_memory = nullptr;
  }
};

// The hook goes in once per load of the DLL; here once per test case, after cv::Stop.
TEST_CASE("an item the hook sees given is one ItemGained, emitted from a job") {
  const ItemEngine e;
  implementation_ran = 0;
  Received().clear();
  test::AcceptHooks();
  test::OnGameThread([](ue::GameThread game_thread) { CHECK(cv::OnFirstTick(game_thread)); });
  const GainItemFn detour = Detour();
  REQUIRE(detour != nullptr);
  CHECK_EQ(cv::SeenGains().implementation,
           // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- as above
           reinterpret_cast<Address>(&RpcServerGainItemImplementation));
  cv::Subscribe(&Receive);

  const int before = cv::SeenGains().gains;

  // The performance suite's calls: no article, so nothing is counted or queued.
  detour(memory::Pointer(e.component), nullptr, 0);
  CHECK_EQ(implementation_ran, 1);
  CHECK_EQ(cv::SeenGains().gains, before);
  CHECK(test::Jobs().empty());

  // A pickup as the game calls it: the player's component, the article, the count.
  test::SetTick(9120);
  detour(memory::Pointer(e.component), memory::Pointer(e.article), 1);
  CHECK_EQ(implementation_ran, 2);
  CHECK_EQ(cv::SeenGains().gains, before + 1);
  CHECK(Received().empty());  // only queued
  test::SetTick(9121);        // the job runs a tick or more later: the event keeps the hook's tick
  test::OnGameThread(cv::OnEveryTick);
  test::RunJobs();
  REQUIRE_EQ(Received().size(), 1);
  CHECK_EQ(Received()[0].tick, 9120);
  const auto& gained = std::get<cv::ItemGained>(Received()[0].data);
  CHECK_EQ(gained.article, "DA_Item_Expendables_NonEssential_9");
  CHECK_EQ(gained.count, 1);
  CHECK_EQ(gained.owner, "BP_Player_C_0");

  // A component the engine destroyed before the job ran: still a gain, without its owner.
  test::Logged().clear();
  detour(memory::Pointer(e.dying_component), memory::Pointer(e.article), 3);
  test::OnGameThread(cv::OnEveryTick);
  test::RunJobs();
  REQUIRE_EQ(Received().size(), 2);
  const auto& orphan = std::get<cv::ItemGained>(Received()[1].data);
  CHECK_EQ(orphan.article, "DA_Item_Expendables_NonEssential_9");
  CHECK_EQ(orphan.count, 3);
  CHECK_EQ(orphan.owner, "");
  CHECK_EQ(test::Logged(), std::vector<std::string>{"error: items: the article or the component "
                                                    "was gone before its job ran"});

  cv::Unsubscribe(&Receive);
  cv::Stop();
}

TEST_CASE("one restoration grant and two UI lookups emit one event with the original tick") {
  RestorationEngine e;
  Received().clear();
  test::AcceptHooks();
  test::OnGameThread([](ue::GameThread game_thread) { REQUIRE(cv::OnFirstTick(game_thread)); });
  const auto gain = Detour();
  const auto lookup = LookupDetour();
  REQUIRE(gain != nullptr);
  REQUIRE(lookup != nullptr);
  cv::Subscribe(&Receive);

  // These calls, and the two lookups of the same article on confirm, come from the live
  // Prometheus II trace (research/restorations.md).
  const auto observe_lookup = [&] {
    e.memory.Write(e.out, ue::FName{});
    CHECK(lookup(memory::Pointer(e.ui), memory::Pointer(e.out), memory::Pointer(e.reward)) ==
          memory::Pointer(e.out));
  };
  const auto report_flag = [](ue::GameThread game_thread, std::string_view name) {
    // A whole-table pass publishes at the current game tick, before its original engine work.
    cv::Emit(game_thread, {.tick = ue::TickCount(),
                           .data = cv::FlagSet{.name = std::string(name),
                                               .map = cv::FlagMap::kBool,
                                               .old = 0,
                                               .now = 1,
                                               .setter = cv::Setter::kNone}});
  };
  test::SetTick(71);
  observe_lookup();
  test::SetTick(72);
  test::OnGameThread(cv::OnEveryTick);
  test::RunJobs();
  CHECK(Received().empty());

  gain(memory::Pointer(e.component), memory::Pointer(e.reward), 1);
  test::OnGameThread([&](ue::GameThread thread) { report_flag(thread, "previous_tick"); });
  Received().clear();
  test::SetTick(73);
  test::OnGameThread(cv::OnEveryTick);
  test::RunJobs();
  REQUIRE_EQ(Received().size(), 1);
  CHECK(std::holds_alternative<cv::ItemGained>(Received().front().data));
  Received().clear();

  test::OnGameThread([&](ue::GameThread thread) { report_flag(thread, "same_tick"); });
  Received().clear();
  gain(memory::Pointer(e.component), memory::Pointer(e.reward), 1);
  observe_lookup();
  observe_lookup();
  CHECK(Received().empty());
  test::SetTick(74);
  test::OnGameThread(cv::OnEveryTick);
  test::RunJobs();
  REQUIRE_EQ(Received().size(), 2);
  CHECK(std::holds_alternative<cv::ItemGained>(Received().front().data));
  const auto* restored = std::get_if<cv::VestigeRestored>(&Received().back().data);
  REQUIRE(restored != nullptr);
  CHECK_EQ(Received().back().tick, 73);
  CHECK_EQ(restored->article, "DA_Item_BloodCrystal_CrystalNormal_243");
  CHECK_EQ(restored->count, 1);
  CHECK_EQ(restored->memory, "Memory_e02430.Museum.PlayerStart");
  CHECK_EQ(restored->memory_row, "Memory_e02430");
  CHECK_EQ(restored->symbol, "e02430");
  REQUIRE_EQ(restored->flags.size(), 1);
  CHECK_EQ(restored->flags.front().name, "same_tick");
}

}  // namespace

}  // namespace cvap
