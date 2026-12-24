// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/death.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "doctest/doctest.h"

#include "base/error.h"
#include "base/memory.h"
#include "cv/cv.h"
#include "cv/events.h"
#include "support/fake_host.h"
#include "support/fake_memory.h"
#include "ue/fake_engine.h"
#include "ue/game_thread.h"
#include "ue/task_queue.h"
#include "ue/ue.h"

// The game thread's queue, faked: game_thread.cc hooks the engine's tick, which a test has none
// of. A queued job waits here until the test runs it.
namespace cvap::ue {

namespace {

struct Queued {
  std::string name;
  Job job;
};
std::vector<Queued>& Jobs() {
  static std::vector<Queued> jobs;
  return jobs;
}
uint64_t tick = 0;

}  // namespace

Result<void> QueueOnGameThread(std::string_view name, Job job) {
  Jobs().push_back({.name = std::string(name), .job = std::move(job)});
  return {};
}
uint64_t TickCount() { return tick; }
Object Engine(GameThread /*game_thread*/) { return {}; }

}  // namespace cvap::ue

namespace cvap {

namespace {

using memory::Address;
using test::FakeEngine;

// EPropertyFlags and EFunctionFlags (UE 4.18): CPF_Parm, CPF_ReturnParm; FUNC_Native|FUNC_Static.
constexpr uint64_t kParm = 0x80;
constexpr uint64_t kReturnParm = 0x480;
constexpr uint32_t kNativeStatic = 0x400 | 0x2000;

// The implementation the game's C++ has: what the hook's original runs.
int implementation_ran = 0;
void OnPlayerDeathImplementation(void* /*world_context*/, void* /*target*/) {
  ++implementation_ran;
}
using OnPlayerDeathFn = void (*)(void*, void*);

Result<Address> FindImplementations(std::string_view function, Address /*thunk*/) {
  if (function != "AIDataManager:OnPlayerDeath") return Fail("no pattern");
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- a function as the game has it
  return reinterpret_cast<Address>(&OnPlayerDeathImplementation);
}

// research/engine.md's AIDataManager:OnPlayerDeath(WorldContextObject, target), static and native,
// and a player character as the game has one: BP_Player_C_0 in MainGame's PersistentLevel. Also
// the module's other declaration, CharacterHelper:TryExecuteDeath(target, DownType,
// IsSkipDeathAnimation, IsForce) -> bool, whose DownType is an EnumProperty of ECharacterDownType
// ("Enums").
struct DeathEngine {
  test::FakeMemory memory;
  FakeEngine fake{memory};
  Address code = memory.Allocate(16);  // its thunk: a ret
  Address manager = fake.MakeClass("AIDataManager", fake.ObjectClass());
  Address on_death = fake.AddFunction(manager, "OnPlayerDeath", kNativeStatic, 16, 0xFFFF, code);
  Address world = fake.AddObject("MainGame", fake.ObjectClass(), fake.Package());
  Address level = fake.AddObject("PersistentLevel", fake.ObjectClass(), world);
  Address character = fake.AddObject("BP_Player_C_0", fake.ObjectClass(), level);
  // One the engine is destroying (pending kill) by the time the job runs.
  Address destroyed =
      fake.AddObject("BP_Player_C_1", fake.ObjectClass(), level, 0, FakeEngine::kIfPendingKill);

  DeathEngine() {
    memory.Write<uint8_t>(code, 0xC3);
    ue::Globals globals = fake.Globals();
    globals.find_implementation = &FindImplementations;
    ue::SetGlobals(globals);
    test::UseFakeHost();
    const Address object = fake.PropertyClass("ObjectProperty");
    fake.AddProperty(on_death, "WorldContextObject", object, 0, 8, kParm);
    fake.AddProperty(on_death, "target", object, 8, 8, kParm);
    AddTryExecuteDeath(object);
  }

  void AddTryExecuteDeath(Address object) {
    static constexpr std::array<std::pair<std::string_view, int64_t>, 6> kDownTypes = {{
        {"ECharacterDownType::None", 0},
        {"ECharacterDownType::Prone", 1},
        {"ECharacterDownType::Supine", 2},
        {"ECharacterDownType::Stun", 3},
        {"ECharacterDownType::Custom", 4},
        {"ECharacterDownType::ECharacterDownType_MAX", 5},
    }};
    const Address down_types = fake.MakeEnum("ECharacterDownType", kDownTypes);
    const Address helper = fake.MakeClass("CharacterHelper", fake.ObjectClass());
    const Address death = fake.AddFunction(helper, "TryExecuteDeath", kNativeStatic, 12, 11, 0);
    const Address boolean = fake.PropertyClass("BoolProperty");
    fake.AddProperty(death, "target", object, 0, 8, kParm);
    const Address down_type =
        fake.AddProperty(death, "DownType", fake.PropertyClass("EnumProperty"), 8, 1, kParm);
    const Address underlying = fake.AddInnerProperty(down_type, "UnderlyingType",
                                                     fake.PropertyClass("ByteProperty"), 0, 1);
    memory.Write(down_type + FakeEngine::kPropertyInner, underlying);
    memory.Write(down_type + FakeEngine::kEnumPropertyEnum, down_types);
    for (const auto& [name, offset, flags] :
         {std::tuple{"IsSkipDeathAnimation", 9, kParm}, std::tuple{"IsForce", 10, kParm},
          std::tuple{"ReturnValue", 11, kReturnParm}}) {
      const Address flag = fake.AddProperty(death, name, boolean, offset, 1, flags);
      memory.Write<uint8_t>(flag + FakeEngine::kBoolFieldMask, 0xFF);
    }
  }
};

// Runs fn with a GameThread token: on this thread, as the queue's own.
void OnGameThread(const std::function<void(ue::GameThread)>& fn) {
  ue::TaskQueue queue;
  queue.RunQueued();
  REQUIRE(queue.Run(fn, std::chrono::seconds(1)));
}

// Runs the jobs queued so far, each to its last step.
void RunJobs() {
  OnGameThread([](ue::GameThread game_thread) {
    for (const ue::Queued& queued : ue::Jobs()) {
      while (queued.job(game_thread) == ue::Step::kMore) {
      }
    }
  });
  ue::Jobs().clear();
}

std::vector<cv::Event>& Received() {
  static std::vector<cv::Event> received;
  return received;
}
void Receive(ue::GameThread /*game_thread*/, const cv::Event& event) {
  Received().push_back(event);
}

// The detour the fake host was given on the implementation.
OnPlayerDeathFn Detour() {
  for (const test::FakeHook& hook : test::Hooks()) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- a function as the game has it
    if (memory::AddressOf(hook.target) == reinterpret_cast<Address>(&OnPlayerDeathImplementation)) {
      return memory::Function<OnPlayerDeathFn>(memory::AddressOf(hook.detour));
    }
  }
  FAIL("no hook on OnPlayerDeath's implementation");
  return nullptr;
}

// The hook goes in once per test program (as once per load of the DLL), so one test drives it.
TEST_CASE("a death the hook sees is one PlayerDied, emitted from a job, never from the observer") {
  const DeathEngine e;
  test::AcceptHooks();
  OnGameThread([](ue::GameThread game_thread) { CHECK(cv::OnFirstTick(game_thread)); });
  const OnPlayerDeathFn detour = Detour();
  REQUIRE(detour != nullptr);
  CHECK_EQ(cv::SeenDeaths().implementation,
           // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- as above
           reinterpret_cast<Address>(&OnPlayerDeathImplementation));
  cv::Subscribe(&Receive);

  // The performance suite's calls: no target, so nothing is counted or queued.
  detour(nullptr, nullptr);
  CHECK_EQ(implementation_ran, 1);
  CHECK_EQ(cv::SeenDeaths().deaths, 0);
  CHECK(ue::Jobs().empty());

  // A death as the game calls it: the dying character as both arguments.
  ue::tick = 5862;
  detour(memory::Pointer(e.character), memory::Pointer(e.character));
  CHECK_EQ(implementation_ran, 2);
  CHECK_EQ(cv::SeenDeaths().deaths, 1);
  CHECK(Received().empty());  // only queued
  REQUIRE_EQ(ue::Jobs().size(), 1);
  CHECK_EQ(ue::Jobs()[0].name, "death: PlayerDied");
  ue::tick = 5863;  // the job runs a tick or more later: the event keeps the hook's tick
  RunJobs();
  REQUIRE_EQ(Received().size(), 1);
  CHECK_EQ(Received()[0].tick, 5862);
  const auto& died = std::get<cv::PlayerDied>(Received()[0].data);
  CHECK_EQ(died.character, "BP_Player_C_0");
  CHECK_EQ(died.level, "MainGame");

  // A character the engine destroyed before the job ran: still a death, without its names.
  test::Logged().clear();
  detour(memory::Pointer(e.destroyed), memory::Pointer(e.destroyed));
  RunJobs();
  REQUIRE_EQ(Received().size(), 2);
  CHECK_EQ(std::get<cv::PlayerDied>(Received()[1].data).character, "");
  CHECK_EQ(std::get<cv::PlayerDied>(Received()[1].data).level, "");
  CHECK_EQ(test::Logged(), std::vector<std::string>{
                               "error: death: the dying character was gone before its job ran"});

  cv::Unsubscribe(&Receive);
  cv::Stop();
}

}  // namespace

}  // namespace cvap
