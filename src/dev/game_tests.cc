// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "dev/game_tests.h"

#include <windows.h>

#include <array>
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
#include <vector>

#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"
#include "base/timing.h"
#include "build/build.h"
#include "cv/cv.h"
#include "cv/death.h"
#include "cv/player.h"
#include "cv/progress.h"
#include "dev/registry.h"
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

    // Deaths are rare: the suite calls the death hook itself, with nothing for the game or the
    // observer to act on (no death is counted), so it has kJudgedCalls calls to judge.
    const int deaths = cv::SeenDeaths().deaths;
    if (const Result<void> called =
            cv::CallDeathHookIdle(game_thread, static_cast<int>(kJudgedCalls));
        !called) {
      return std::unexpected(called.error());
    }
    CVAP_REQUIRE("deaths counted from the idle calls", deaths, cv::SeenDeaths().deaths);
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
    if (judged == 0) {
      return Fail(
          std::format("no hook has run {} times, though the suite called the death hook "
                      "that often",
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
// 0x6BF2560, research/engine.md), and with a save loaded the progress flags are there (BoolMap
// held 1,950 flags in a test save).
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
    const build::Build* build = build::Detect();
    if (build != nullptr && std::string_view(build->name) == "Steam 1.53.93354") {
      const memory::Address image = memory::AddressOf(GetModuleHandleW(nullptr));
      CVAP_REQUIRE("OnPlayerDeath's implementation RVA", memory::Address{0x6BF2560},
                   on_death - image);
    }

    const Result<cv::ProgressFlags> flags = cv::ProgressFlags::Find(game_thread);
    if (!flags) return std::unexpected(flags.error());
    if (!*flags) return Skipped("no progress flag table (load a save)");
    if (flags->Bools().Empty()) return Fail("BoolMap is empty with a save loaded");
    return Passed();
  });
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
