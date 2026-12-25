// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/items.h"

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
#include "support/fake_host.h"
#include "support/fake_memory.h"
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

// The hook goes in once per load of the DLL; here once per test case, after cv::Stop.
TEST_CASE("an item the hook sees given is one ItemGained, emitted from a job") {
  const ItemEngine e;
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

}  // namespace

}  // namespace cvap
