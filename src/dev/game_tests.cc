// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "dev/game_tests.h"

#include <windows.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <format>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"
#include "base/timing.h"
#include "build/build.h"
#include "cv/arena_gate.h"
#include "cv/bosses.h"
#include "cv/button_events.h"
#include "cv/chests.h"
#include "cv/cv.h"
#include "cv/death.h"
#include "cv/events.h"
#include "cv/flag_copy.h"
#include "cv/flag_journal.h"
#include "cv/flow.h"
#include "cv/grants.h"
#include "cv/items.h"
#include "cv/partner.h"
#include "cv/pickups.h"
#include "cv/player.h"
#include "cv/progress.h"
#include "cv/restorations.h"
#include "cv/save.h"
#include "cv/shops.h"
#include "dev/registry.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/task_queue.h"
#include "ue/ue.h"

// static rather than an anonymous namespace: the suites' lambdas go into std::function (README,
// "Releases").
namespace cvap::dev {

// A suite's outcome: passed, or skipped with the reason. A failure is the Result's error.
struct Verdict {
  bool skipped = false;
  std::string why;
};
using Outcome = Result<Verdict>;

static Verdict Passed() { return {}; }
static Verdict Skipped(std::string why) { return {.skipped = true, .why = std::move(why)}; }

// expected == actual, or a failure that says both.
template <typename T>
static Result<void> Expect(std::string_view what, const T& expected, const T& actual) {
  if (expected == actual) return {};
  return Fail(std::format("{} is {}, not {}", what, actual, expected));
}

// NOLINTNEXTLINE(cppcoreguidelines-macro-usage) -- it returns from the test that uses it
#define CVAP_REQUIRE(...)                                           \
  if (const Result<void> checked = Expect(__VA_ARGS__); !checked) { \
    return std::unexpected(checked.error());                        \
  }

// Runs fn on the game thread, or skips when the engine hasn't ticked (the title screen).
template <typename Fn>
static Outcome OnGameThread(Fn fn) {
  if (!ue::GameThreadReady()) return Skipped("the engine hasn't ticked yet (load a save)");
  Outcome outcome = Passed();
  const Result<void> ran = ue::RunOnGameThread(
      [&](ue::GameThread game_thread) { outcome = fn(game_thread); }, std::chrono::seconds(30));
  if (!ran) return std::unexpected(ran.error());
  return outcome;
}

// The build is one the mod knows.
static Outcome BuildKnown(const Call& /*call*/) {
  const build::Build* build = build::Detect();
  if (build == nullptr) return Fail("the game's build is not a known one");
  return Passed();
}

// The signatures find the engine's globals, and they check against the live engine.
static Outcome EngineFound(const Call& call) {
  const Result<build::Engine> engine = build::FindEngine(call.Host());
  if (!engine) return std::unexpected(engine.error());
  const Result<bool> checked = build::CheckEngine(call.Host(), *engine);
  if (!checked) return std::unexpected(checked.error());
  if (!*checked) return Skipped("the engine hasn't started");
  return Passed();
}

// Name 0 is None, and the first object is /Script/CoreUObject (stock UE 4.18).
static Outcome Names(const Call& /*call*/) {
  CVAP_REQUIRE("name 0", std::string("None"), ue::Name(0));

  return OnGameThread([](ue::GameThread game_thread) -> Outcome {
    ue::Object first;
    ue::ForEachObject(game_thread, [&](ue::Object object) {
      first = object;
      return false;
    });

    CVAP_REQUIRE("the first object's path", std::string("/Script/CoreUObject"), ue::Path(first));
    return Passed();
  });
}

// Classes by name, their supers and sizes (research/engine.md: AppGameEngine derives from
// GameEngine; UObject is 0x28 bytes in 4.18).
static Outcome Classes(const Call& /*call*/) {
  return OnGameThread([](ue::GameThread game_thread) -> Outcome {
    const ue::Class object = ue::FindClass(game_thread, "Object");
    const ue::Class game_engine = ue::FindClass(game_thread, "GameEngine");
    const ue::Class app_game_engine = ue::FindClass(game_thread, "AppGameEngine");
    if (!object || !game_engine || !app_game_engine) {
      return Fail("Object, GameEngine or AppGameEngine not found");
    }

    CVAP_REQUIRE("AppGameEngine's super", std::string("GameEngine"),
                 ue::ObjectName(ue::SuperClass(app_game_engine)));
    CVAP_REQUIRE("Object's size", 0x28, ue::StructSize(object));
    const ue::Object engine = ue::FindInstance(game_thread, app_game_engine);
    if (!engine) return Fail("no AppGameEngine object");
    CVAP_REQUIRE("the engine object the tick hook kept", engine.Address(),
                 ue::Engine(game_thread).Address());
    return Passed();
  });
}

// The budgets of docs/standards/performance.md: finding the game layer's objects walks no object
// array; each hook's observer averages at most kHookBudget once it has run kJudgedCalls times;
// the first tick took at most kFirstTickBudget; the queue keeps its budget with bulk work, and no
// step of the mod's jobs took over kLongStep.
static constexpr auto kHookBudget = std::chrono::microseconds(1);
static constexpr uint64_t kJudgedCalls = 1000;
static constexpr auto kFirstTickBudget = std::chrono::milliseconds(50);

// Bulk work given to the queue as kBulkSteps steps of kBulkStep each (50 ms in all, a hitch if it
// ran at once) is spread over ticks: no tick starts a step of it once the budget is used, and no
// frame while it runs reaches 50 ms (docs/standards/performance.md).
static constexpr int kBulkSteps = 100;
static constexpr auto kBulkStep = std::chrono::microseconds(500);
static constexpr auto kHitch = std::chrono::milliseconds(50);  // as the frame timing counts one
static constexpr auto kTickWait = std::chrono::seconds(5);
// A step of the mod's jobs over 5 times the queue's budget should have been split.
static constexpr auto kLongStep = 5 * ue::kTickBudget;

// What the bulk job saw at each step: the tick it ran in, and how long it took.
struct BulkStep {
  uint64_t tick = 0;
  timing::nanoseconds took{0};
};

// The queue starts a step only while its tick has used less than its budget, so in each tick the
// steps of the bulk job before its last one there took less than the budget together.
static Result<void> CheckBulk(const std::vector<BulkStep>& steps) {
  timing::nanoseconds before_last{0};  // the current tick's steps but its last
  for (std::size_t i = 1; i <= steps.size(); ++i) {
    if (i < steps.size() && steps[i].tick == steps[i - 1].tick) {
      before_last += steps[i - 1].took;
      continue;
    }
    if (before_last >= ue::kTickBudget) {
      return Fail(
          std::format("a tick started a step of the bulk job after {} of it, past the "
                      "queue's budget of {}",
                      timing::Describe(before_last), timing::Describe(ue::kTickBudget)));
    }
    before_last = timing::nanoseconds(0);
  }
  return {};
}

// The tick hook's frame times (ue/game_thread.h registers them as "frame"): their count over
// 50 ms, since the last `perf`.
static Result<uint64_t> Hitches() {
  for (const timing::Named& named : timing::Registered()) {
    if (named.name == "frame") return named.timing->Peek().slow;
  }
  return Fail("no frame timing registered");
}

// Returns once the game thread has ticked past `tick`: then the frame that ended it is timed.
static Result<void> TickedPast(uint64_t tick) {
  for (int tries = 0; ue::TickCount() <= tick; ++tries) {
    if (tries == 100) return Fail(std::format("the game thread didn't tick past {}", tick));
    if (const Result<void> ran = ue::RunOnGameThread([](ue::GameThread) {}, kTickWait); !ran) {
      return ran;
    }
  }
  return {};
}

static Result<void> QueueKeepsItsBudget() {
  struct Bulk {
    std::vector<BulkStep> steps;  // written on the game thread, read after `done`
    std::promise<void> done;
  };
  const Result<uint64_t> before = Hitches();
  if (!before) return std::unexpected(before.error());
  const auto bulk = std::make_shared<Bulk>();
  const std::future<void> done = bulk->done.get_future();
  const Result<void> queued =
      ue::QueueOnGameThread("performance suite: bulk", [bulk](ue::GameThread) {
        const timing::Clock::time_point start = timing::Clock::now();
        while (timing::Clock::now() - start < kBulkStep) {
        }
        bulk->steps.push_back({.tick = ue::TickCount(), .took = timing::Clock::now() - start});
        if (std::cmp_less(bulk->steps.size(), kBulkSteps)) return ue::Step::kMore;
        bulk->done.set_value();
        return ue::Step::kDone;
      });
  if (!queued) return queued;
  if (done.wait_for(std::chrono::seconds(10)) != std::future_status::ready) {
    return Fail("the bulk job didn't finish within 10 s");
  }
  if (const Result<void> checked = CheckBulk(bulk->steps); !checked) return checked;

  if (const Result<void> ticked = TickedPast(bulk->steps.back().tick); !ticked) return ticked;
  const Result<uint64_t> after = Hitches();
  if (!after) return std::unexpected(after.error());
  if (*after != *before) {
    return Fail(std::format("{} frame(s) took over {} while the bulk job ran", *after - *before,
                            timing::Describe(kHitch)));
  }
  return {};
}

// Deaths and items given are rare: the suite calls their hooks itself, kJudgedCalls times each,
// with nothing for the game or the observers to act on (none is counted), so each has calls to
// judge.
static Result<void> CallRareHooks(ue::GameThread game_thread) {
  const int deaths = cv::SeenDeaths().deaths;
  if (const Result<void> called =
          cv::CallDeathHookIdle(game_thread, static_cast<int>(kJudgedCalls));
      !called) {
    return called;
  }
  CVAP_REQUIRE("deaths counted from the idle calls", deaths, cv::SeenDeaths().deaths);

  const int gains = cv::SeenGains().gains;
  if (const Result<void> called = cv::CallItemHookIdle(game_thread, static_cast<int>(kJudgedCalls));
      !called) {
    return called;
  }
  CVAP_REQUIRE("items counted from the idle calls", gains, cv::SeenGains().gains);
  // The release path, not the cancel path that returns at once: idle cancels would hide real
  // releases' cost in the input hook's mean.
  const auto release = cv::CallPickupReleaseIdle(game_thread, static_cast<int>(kJudgedCalls));
  if (!release) return release;
  const auto hold = cv::CallPickupHoldIdle(game_thread, static_cast<int>(kJudgedCalls));
  if (!hold) return hold;
  const auto chest = cv::CallChestStateIdle(game_thread, static_cast<int>(kJudgedCalls));
  if (!chest) return chest;
  const auto chest_input = cv::CallChestInputIdle(game_thread, static_cast<int>(kJudgedCalls));
  if (!chest_input) return chest_input;
  const auto award = cv::CallAwardGuardIdle(game_thread, static_cast<int>(kJudgedCalls));
  if (!award) return award;
  const auto restoration =
      cv::CallRestorationLookupIdle(game_thread, static_cast<int>(kJudgedCalls));
  if (!restoration) return restoration;
  const auto boss = cv::CallBossRewardIdle(game_thread, static_cast<int>(kJudgedCalls));
  if (!boss) return boss;
  const auto save = cv::CallSaveTaskObserverIdle(game_thread, static_cast<int>(kJudgedCalls));
  if (!save) return save;
  const auto partner = cv::CallSetBuddyObserverIdle(game_thread, static_cast<int>(kJudgedCalls));
  if (!partner) return partner;
  const auto arena = cv::CallArenaObserverIdle(game_thread, static_cast<int>(kJudgedCalls));
  if (!arena) return arena;
  const auto buttons = cv::CallButtonObserversIdle(game_thread, static_cast<int>(kJudgedCalls));
  if (!buttons) return buttons;
  return cv::CallShopPurchaseIdle(game_thread, static_cast<int>(kJudgedCalls));
}

static Outcome Performance(const Call& /*call*/) {
  if (!ue::GameThreadReady()) return Skipped("the engine hasn't ticked yet (load a save)");
  if (const Result<void> queue = QueueKeepsItsBudget(); !queue) {
    return std::unexpected(queue.error());
  }

  return OnGameThread([](ue::GameThread game_thread) -> Outcome {
    const uint64_t walks = ue::ObjectWalks();
    const Result<cv::Player> player = cv::Player::Find(game_thread);
    if (!player) return std::unexpected(player.error());
    const Result<cv::ProgressFlags> flags = cv::ProgressFlags::Find(game_thread);
    if (!flags) return std::unexpected(flags.error());
    CVAP_REQUIRE("walks of the object array while finding the player and the flags", walks,
                 ue::ObjectWalks());

    // The hooks are called before any verdict, so a failing verdict still leaves their timings for
    // `perf`.
    if (const Result<void> called = CallRareHooks(game_thread); !called) {
      return std::unexpected(called.error());
    }

    const std::optional<std::chrono::nanoseconds> first_tick = ue::FirstTickDuration();
    if (!first_tick) return Fail("no first tick recorded, though the engine has ticked");
    if (*first_tick > kFirstTickBudget) {
      return Fail(std::format("the first tick took {}, over its budget of {}",
                              timing::Describe(*first_tick), timing::Describe(kFirstTickBudget)));
    }

    const ue::QueueSummary queue = ue::PeekQueueSummary();
    if (queue.longest_step > kLongStep) {
      return Fail(std::format("a step of the job \"{}\" took {}, over {}: split it",
                              queue.longest_step_job, timing::Describe(queue.longest_step),
                              timing::Describe(kLongStep)));
    }

    int judged = 0;
    for (const timing::Named& named : timing::Registered()) {
      if (!named.name.starts_with("hook ")) continue;
      const timing::Summary s = named.timing->Peek();
      if (s.count < kJudgedCalls) continue;
      ++judged;
      if (s.Mean() > kHookBudget) {
        return Fail(std::format("{}'s observer: {}, over its mean budget of {}", named.name,
                                timing::Describe(s, named.timing->Slow()),
                                timing::Describe(kHookBudget)));
      }
    }
    // The award guard is a guarded hook, timed as a guard, but it runs on every award.
    const timing::Summary award = cv::AwardGuardTime().Peek();
    if (award.Mean() > kHookBudget) {
      return Fail(std::format("the award guard's observer: {}, over its mean budget of {}",
                              timing::Describe(award, cv::AwardGuardTime().Slow()),
                              timing::Describe(kHookBudget)));
    }
    if (judged == 0) {
      return Fail(
          std::format("no hook has run {} times, though the suite called the death and item "
                      "hooks that often",
                      kJudgedCalls));
    }
    return Passed();
  });
}

// GameplayStatics:GetPlayerCharacter, which cv::Player::Find calls, as research/engine.md records
// it: flags 0x14022401, 24 bytes of parameters with the return at 16, a native thunk; on Steam
// 1.53.93354 its Func is at RVA 0x2334B60.
static Outcome Functions(const Call& /*call*/) {
  return OnGameThread([](ue::GameThread game_thread) -> Outcome {
    const ue::Function function =
        ue::FindFunction(game_thread, "GameplayStatics:GetPlayerCharacter");
    if (!function) return Fail("GameplayStatics:GetPlayerCharacter not found");

    const ue::FunctionInfo info = ue::ReadFunctionInfo(function);
    CVAP_REQUIRE("GetPlayerCharacter's flags", uint32_t{0x14022401}, info.flags);
    CVAP_REQUIRE("GetPlayerCharacter's parameter size", 24, info.parms_size);
    CVAP_REQUIRE("GetPlayerCharacter's return offset", 16, info.return_offset);
    if (info.native == 0) return Fail("GetPlayerCharacter has no native thunk");

    const build::Build* build = build::Detect();
    if (build != nullptr && std::string_view(build->name) == "Steam 1.53.93354") {
      const memory::Address image = memory::AddressOf(GetModuleHandleW(nullptr));
      CVAP_REQUIRE("GetPlayerCharacter's Func RVA", memory::Address{0x2334B60}, info.func - image);
    }
    return Passed();
  });
}

// A call through ProcessEvent: KismetMathLibrary:Add_IntInt(2, 3) on its default object is 5.
static Outcome CallFunction(const Call& /*call*/) {
  return OnGameThread([](ue::GameThread game_thread) -> Outcome {
    const ue::Function add = ue::FindFunction(game_thread, "KismetMathLibrary:Add_IntInt");
    const ue::Class library = ue::FindClass(game_thread, "KismetMathLibrary");
    const ue::Object default_object = ue::DefaultObject(game_thread, library);
    if (!add || !default_object) return Fail("KismetMathLibrary:Add_IntInt not found");

    ue::Params params(add);
    if (const Result<void> a = params.Set("A", int32_t{2}); !a) {
      return std::unexpected(a.error());
    }
    if (const Result<void> b = params.Set("B", int32_t{3}); !b) {
      return std::unexpected(b.error());
    }

    ue::Call(game_thread, default_object, params);
    const Result<int32_t> sum = params.ReturnValue<int32_t>();
    if (!sum) return std::unexpected(sum.error());

    CVAP_REQUIRE("Add_IntInt(2, 3)", int32_t{5}, *sum);
    return Passed();
  });
}

// Every declaration of cv/ resolved on this build (each failure is a line in the log), the death
// hook went on AIDataManager::OnPlayerDeath's implementation (on Steam 1.53.93354 at RVA
// 0x6BF2560, research/engine.md), the item hook on ItemComponent::RPCServer_GainItem's, read from
// the class's vtable (at RVA 0x84F6810, "Hooking a member function"), and with a save loaded the
// progress flags are there (BoolMap held 1,950 flags in a test save).
static Outcome DeclarationsResolved(const Call& /*call*/) {
  return OnGameThread([](ue::GameThread game_thread) -> Outcome {
    std::string refused;
    for (const ue::Declarations* group : cv::Declarations()) {
      if (const Result<void> ready = group->Ready(); !ready) {
        refused += (refused.empty() ? "" : "; ") + ready.error().message;
      }
    }
    if (!refused.empty()) return Fail(refused);

    const memory::Address on_death = cv::SeenDeaths().implementation;
    if (on_death == 0) return Fail("AIDataManager:OnPlayerDeath's implementation isn't hooked");
    const memory::Address rpc_server_gain_item = cv::SeenGains().implementation;
    if (rpc_server_gain_item == 0) {
      return Fail("ItemComponent:RPCServer_GainItem's implementation isn't hooked");
    }
    const build::Build* build = build::Detect();
    if (build != nullptr && std::string_view(build->name) == "Steam 1.53.93354") {
      const memory::Address image = memory::AddressOf(GetModuleHandleW(nullptr));
      CVAP_REQUIRE("OnPlayerDeath's implementation RVA", memory::Address{0x6BF2560},
                   on_death - image);
      CVAP_REQUIRE("RPCServer_GainItem's implementation RVA", memory::Address{0x84F6810},
                   rpc_server_gain_item - image);
    }

    const Result<cv::ProgressFlags> flags = cv::ProgressFlags::Find(game_thread);
    if (!flags) return std::unexpected(flags.error());
    if (!*flags) return Skipped("no progress flag table (load a save)");
    if (flags->Bools().Empty()) return Fail("BoolMap is empty with a save loaded");
    return Passed();
  });
}

// The vtable slot of the native area is shared by the sampled arena Blueprints
// (research/bosses.md).
static Outcome Bosses(const Call& /*call*/) {
  return OnGameThread([](ue::GameThread game_thread) -> Outcome {
    const memory::Address implementation = cv::BossRewardImplementation();
    if (implementation == 0) return Fail("the boss reward implementation isn't hooked");
    const build::Build* build = build::Detect();
    if (build != nullptr && std::string_view(build->name) == "Steam 1.53.93354") {
      const memory::Address image = memory::AddressOf(GetModuleHandleW(nullptr));
      CVAP_REQUIRE("MulticastGainRewards's implementation RVA", memory::Address{0x6A0B170},
                   implementation - image);
    }
    const auto dispatched = cv::CheckBossRewardDispatch(game_thread);
    if (!dispatched) return std::unexpected(dispatched.error());
    if (*dispatched == 0) return Skipped("no boss arena loaded (load a save near an arena)");
    gml::mod::CurrentHost().Info("bosses: verified reward dispatch for {} loaded arenas",
                                 *dispatched);
    // The arena gate's bounded lookup (cv/arena_gate.h) finds each of them in its level.
    const auto listed = cv::CheckLevelActorLookup(game_thread);
    if (!listed) return std::unexpected(listed.error());
    CVAP_REQUIRE("arenas found in their levels' actors", *dispatched, *listed);
    return Passed();
  });
}

static Outcome Restorations(const Call& /*call*/) {
  return OnGameThread([](ue::GameThread game_thread) -> Outcome {
    const auto implementation = cv::RestorationLookupImplementation();
    if (implementation == 0) return Fail("the memory lookup implementation isn't hooked");
    if (const auto expected = build::ExpectedAddress("get_memory_residue_name")) {
      CVAP_REQUIRE("GetMemoryResidueName's implementation address", *expected, implementation);
    }
    const auto called = cv::CallRestorationLookupIdle(game_thread, 1);
    if (!called) return std::unexpected(called.error());
    return Passed();
  });
}

// The item class overrides the interaction's reflected vtable slot. The component's bool
// setter is reached by a direct call from the native pickup path (research/pickups.md).
static Outcome Pickups(const Call& /*call*/) {
  return OnGameThread([](ue::GameThread game_thread) -> Outcome {
    const cv::PickupHooks hooks = cv::SeenPickupHooks();
    if (hooks.input == 0 || hooks.hold == 0) return Fail("pickup hooks are missing");
    const build::Build* build = build::Detect();
    if (build != nullptr && std::string_view(build->name) == "Steam 1.53.93354") {
      const memory::Address image = memory::AddressOf(GetModuleHandleW(nullptr));
      CVAP_REQUIRE("pickup input implementation RVA", memory::Address{0x6AF3270},
                   hooks.input - image);
      CVAP_REQUIRE("hold-state bool write implementation RVA", memory::Address{0x6886D40},
                   hooks.hold - image);
    }
    const auto called = cv::CallPickupInputIdle(game_thread, 1);
    if (!called) return std::unexpected(called.error());
    return Passed();
  });
}

// The state RPC, the item chest override, the award guard and the chest input, checked against
// the live build (research/chests.md).
static Outcome Chests(const Call& /*call*/) {
  return OnGameThread([](ue::GameThread game_thread) -> Outcome {
    const auto functions = cv::ResolvedChestFunctions(game_thread);
    if (!functions) return std::unexpected(functions.error());
    if (functions->set_state == 0) return Fail("the chest state hook is missing");
    if (functions->award == 0) return Fail("the award guard is missing");
    if (functions->input == 0) return Fail("the chest input hook is missing");
    const build::Build* build = build::Detect();
    if (build != nullptr && std::string_view(build->name) == "Steam 1.53.93354") {
      const memory::Address image = memory::AddressOf(GetModuleHandleW(nullptr));
      CVAP_REQUIRE("chest state implementation RVA", memory::Address{0x6A243E0},
                   functions->set_state - image);
      CVAP_REQUIRE("item chest spawn override RVA", memory::Address{0x6B0D960},
                   functions->spawn_contents - image);
      CVAP_REQUIRE("award implementation RVA", memory::Address{0x4E3110}, functions->award - image);
      CVAP_REQUIRE("chest input implementation RVA", memory::Address{0x6A1D6D0},
                   functions->input - image);
    }
    const auto called = cv::CallChestStateIdle(game_thread, 1);
    if (!called) return std::unexpected(called.error());
    return Passed();
  });
}

// The flag journal (cv/progress.h), with a save loaded: its hooks went on the setters'
// implementations (on Steam 1.53.93354 at RVAs 0x6D4FF40 and 0x6D50700, research/engine.md), its
// copy holds as many flags and values as the table, and rewriting a flag and a value with what they
// hold, as resting at a Mistle does 60 times, is seen by each hook and reported as writes that
// changed nothing, with no FlagSet. Each setter is called kJudgedCalls times, for the performance
// suite to judge its observer, in ticks of kRewritesPerTick: under the 1,024 writes the journal
// holds between two ticks (cv::FlagJournal::kMaxPending).
static constexpr int64_t kRewrites = static_cast<int64_t>(kJudgedCalls);
static constexpr int kRewritesPerTick = 500;

// The events during the suite: FlagSets, and the writes FlagWritesUnchanged counted, per setter.
static std::atomic<int> rewritten_set{0};
static std::atomic<int> rewritten_bools{0};
static std::atomic<int> rewritten_values{0};
static void CountRewrites(ue::GameThread /*game_thread*/, const cv::Event& event) {
  if (std::holds_alternative<cv::FlagSet>(event.data)) ++rewritten_set;
  if (const auto* unchanged = std::get_if<cv::FlagWritesUnchanged>(&event.data)) {
    if (unchanged->setter == cv::Setter::kSetGameProgress) rewritten_bools += unchanged->count;
    if (unchanged->setter == cv::Setter::kSetGameProgressInt) rewritten_values += unchanged->count;
  }
}

// Asks `done` on the game thread, each call waiting for the queue, until it holds or 600 ticks
// (10 s at 60 frames a second) have gone by.
template <typename Done>
static Result<bool> WaitOnGameThread(Done done) {
  static constexpr uint64_t kTicks = 600;
  std::optional<uint64_t> first;
  while (true) {
    bool now = false;
    bool late = false;
    const Result<void> ran = ue::RunOnGameThread(
        [&](ue::GameThread game_thread) {
          now = done(game_thread);
          const uint64_t tick = ue::TickCount();
          first = first.value_or(tick);
          late = tick - first.value_or(tick) >= kTicks;
        },
        std::chrono::seconds(30));
    if (!ran) return std::unexpected(ran.error());
    if (now) return true;
    if (late) return false;
  }
}

// The flag and the value the suite rewrites: BoolMap's and ValMap's first.
struct Rewritten {
  std::u16string flag;
  std::u16string value;
};

// On the game thread: the hooks on their implementations, the copy taken and holding as many
// entries as the table.
static Outcome CheckJournal(ue::GameThread game_thread, bool taken, cv::FlagWrites& before,
                            Rewritten& rewritten) {
  before = cv::SeenFlagWrites(game_thread);
  if (before.set_game_progress == 0 || before.set_game_progress_int == 0) {
    return Fail("AppSaveManager's setters aren't hooked");
  }
  const build::Build* build = build::Detect();
  if (build != nullptr && std::string_view(build->name) == "Steam 1.53.93354") {
    const memory::Address image = memory::AddressOf(GetModuleHandleW(nullptr));
    CVAP_REQUIRE("SetGameProgress's implementation RVA", memory::Address{0x6D4FF40},
                 before.set_game_progress - image);
    CVAP_REQUIRE("SetGameProgressInt's implementation RVA", memory::Address{0x6D50700},
                 before.set_game_progress_int - image);
  }
  if (!cv::InField(game_thread)) return Skipped("not in a save's world (load a save)");
  if (!taken) return Fail("the flag journal's copy wasn't taken within 10 s in the world");

  const Result<cv::ProgressFlags> flags = cv::ProgressFlags::Find(game_thread);
  if (!flags) return std::unexpected(flags.error());
  if (!*flags) return Fail("no progress flag table in the world");
  const ue::TMap<ue::FString, bool> bools = flags->Bools();
  const ue::TMap<ue::FString, int32_t> values = flags->Values();
  CVAP_REQUIRE("the copy's flags", static_cast<std::size_t>(bools.Num()), before.bools);
  CVAP_REQUIRE("the copy's values", static_cast<std::size_t>(values.Num()), before.values);
  if (bools.begin() == bools.end() || values.begin() == values.end()) {
    return Fail("BoolMap or ValMap is empty with a save loaded");
  }
  rewritten = {.flag = (*bools.begin()).key.Wide(), .value = (*values.begin()).key.Wide()};
  return Passed();
}

// Rewrites `symbol` kRewrites times, kRewritesPerTick a tick, each batch compared before the next.
static Outcome Rewrite(cv::FlagMap map, const std::u16string& symbol) {
  for (int64_t done = 0; done < kRewrites; done += kRewritesPerTick) {
    int64_t compared = 0;
    const Outcome rewrote = OnGameThread([&](ue::GameThread game_thread) -> Outcome {
      const cv::FlagWrites before = cv::SeenFlagWrites(game_thread);
      compared = before.unchanged + before.changed + before.unknown + before.outside;
      return cv::RewriteFlag(game_thread, map, symbol, kRewritesPerTick).transform(Passed);
    });
    if (!rewrote) return rewrote;
    const Result<bool> drained = WaitOnGameThread([&](ue::GameThread game_thread) {
      const cv::FlagWrites now = cv::SeenFlagWrites(game_thread);
      return now.unchanged + now.changed + now.unknown + now.outside >= compared + kRewritesPerTick;
    });
    if (!drained) return std::unexpected(drained.error());
    if (!*drained) return Fail("the journal didn't compare a batch of rewrites within 10 s");
  }
  return Passed();
}

// What the journal counted for the rewrites, against what it had before.
static Outcome CheckRewrites(const cv::FlagWrites& before, const cv::FlagWrites& after) {
  CVAP_REQUIRE("writes dropped", before.dropped, after.dropped);
  if (after.recorded - before.recorded < 2 * kRewrites) {
    return Fail(std::format("the hooks recorded {} of {} rewrites",
                            after.recorded - before.recorded, 2 * kRewrites));
  }
  if (after.unchanged - before.unchanged < 2 * kRewrites) {
    return Fail(std::format("{} of {} rewrites compared unchanged",
                            after.unchanged - before.unchanged, 2 * kRewrites));
  }
  CVAP_REQUIRE("FlagSet events while rewriting", 0, rewritten_set.load());
  if (rewritten_bools < kRewrites || rewritten_values < kRewrites) {
    return Fail(std::format("FlagWritesUnchanged counted {} and {} of {} rewrites each",
                            rewritten_bools.load(), rewritten_values.load(), kRewrites));
  }
  return Passed();
}

static Outcome FlagJournal(const Call& /*call*/) {
  if (!ue::GameThreadReady()) return Skipped("the engine hasn't ticked yet (load a save)");
  // After a reload the copy is taken over the first ticks.
  const Result<bool> taken = WaitOnGameThread([](ue::GameThread game_thread) {
    return !cv::InField(game_thread) || cv::SeenFlagWrites(game_thread).taken;
  });
  if (!taken) return std::unexpected(taken.error());
  Rewritten rewritten;
  cv::FlagWrites before;
  const Outcome checked = OnGameThread([&](ue::GameThread game_thread) {
    return CheckJournal(game_thread, *taken, before, rewritten);
  });
  if (!checked || checked->skipped) return checked;

  rewritten_set = 0;
  rewritten_bools = 0;
  rewritten_values = 0;
  cv::Subscribe(&CountRewrites);
  Outcome rewrote = Rewrite(cv::FlagMap::kBool, rewritten.flag);
  if (rewrote) rewrote = Rewrite(cv::FlagMap::kValue, rewritten.value);
  cv::FlagWrites after;
  const Result<void> read = ue::RunOnGameThread(
      [&](ue::GameThread game_thread) { after = cv::SeenFlagWrites(game_thread); },
      std::chrono::seconds(30));
  cv::Unsubscribe(&CountRewrites);
  if (!rewrote) return rewrote;
  if (!read) return std::unexpected(read.error());
  return CheckRewrites(before, after);
}

// The tick hook runs queued work on the game thread, once a tick.
static Outcome Tick(const Call& /*call*/) {
  if (!ue::GameThreadReady()) return Skipped("the engine hasn't ticked yet (load a save)");

  const uint64_t before = ue::TickCount();
  uint32_t ran_on = 0;
  for (int i = 0; i < 2; ++i) {
    const Result<void> ran = ue::RunOnGameThread(
        [&](ue::GameThread) { ran_on = GetCurrentThreadId(); }, std::chrono::seconds(30));
    if (!ran) return std::unexpected(ran.error());
  }

  CVAP_REQUIRE("the thread the work ran on", ue::GameThreadId(), ran_on);
  if (ue::TickCount() <= before) return Fail("the tick count didn't move");
  return Passed();
}

// After a hot reload, the game thread works again (the reload itself is task game-test's).
static Outcome Reload(const Call& call) {
  if (call.Host().Generation() == 0) {
    return Skipped("no hot reload yet (task game-test reloads first)");
  }

  if (const Result<void> ready = ue::GameThreadReady(); !ready) {
    return Fail(
        std::format("after reload {}: {}", call.Host().Generation(), ready.error().message));
  }

  return ue::RunOnGameThread([](ue::GameThread) {}, std::chrono::seconds(30)).transform([] {
    return Passed();
  });
}

static Outcome Shops(const Call& /*call*/) {
  return OnGameThread([](ue::GameThread game_thread) -> Outcome {
    const memory::Address implementation = cv::ShopPurchaseImplementation();
    if (implementation == 0) return Fail("the purchase implementation isn't hooked");
    if (const auto expected = build::ExpectedAddress("buy_item")) {
      CVAP_REQUIRE("BuyItem implementation address", *expected, implementation);
    }
    const auto checked = cv::CheckShopData(game_thread);
    if (!checked) return std::unexpected(checked.error());
    return Passed();
  });
}

#undef CVAP_REQUIRE

struct Suite {
  std::string_view name;
  Outcome (*run)(const Call& call);
};

static constexpr std::array kSuites = {
    Suite{.name = "build", .run = &BuildKnown},
    Suite{.name = "engine", .run = &EngineFound},
    Suite{.name = "names", .run = &Names},
    Suite{.name = "classes", .run = &Classes},
    Suite{.name = "functions", .run = &Functions},
    Suite{.name = "call", .run = &CallFunction},
    Suite{.name = "declarations", .run = &DeclarationsResolved},
    Suite{.name = "progress", .run = &FlagJournal},
    Suite{.name = "bosses", .run = &Bosses},
    Suite{.name = "pickups", .run = &Pickups},
    Suite{.name = "chests", .run = &Chests},
    Suite{.name = "restorations", .run = &Restorations},
    Suite{.name = "shops", .run = &Shops},
    Suite{.name = "performance", .run = &Performance},
    Suite{.name = "tick", .run = &Tick},
    Suite{.name = "reload", .run = &Reload},
};

Result<void> RunGameTests(const Call& call) {
  std::string out;
  for (const Suite& suite : kSuites) {
    const Outcome outcome = suite.run(call);
    if (!outcome) {
      out += std::format("fail {}: {}\n", suite.name, outcome.error().message);
    } else if (outcome->skipped) {
      out += std::format("skip {}: {}\n", suite.name, outcome->why);
    } else {
      out += std::format("pass {}\n", suite.name);
    }
  }

  call.Reply().Text(out.c_str());
  return {};
}

}  // namespace cvap::dev
