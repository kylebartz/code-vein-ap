#include "dev/game_tests.hpp"

#include <windows.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <expected>
#include <format>
#include <string>
#include <string_view>
#include <utility>

#include <gml/mod.hpp>

#include "base/error.hpp"
#include "base/memory.hpp"
#include "build/build.hpp"
#include "dev/registry.hpp"
#include "ue/game_thread.hpp"
#include "ue/ue.hpp"

// static rather than an anonymous namespace: the suites' lambdas go into std::function (README,
// "Releases").
namespace cvap::dev {

using namespace std::chrono_literals;

// A suite's outcome: passed, or skipped with the reason. A failure is the Result's error.
struct Verdict {
  bool skipped = false;
  std::string why;
};
using Outcome = Result<Verdict>;

static Verdict passed() { return {}; }
static Verdict skipped(std::string why) { return {.skipped = true, .why = std::move(why)}; }

// expected == actual, or a failure that says both.
template <typename T>
static Result<void> expect(std::string_view what, const T& expected, const T& actual) {
  if (expected == actual) return {};
  return fail(std::format("{} is {}, not {}", what, actual, expected));
}

#define CVAP_REQUIRE(...)                                           \
  if (const Result<void> checked = expect(__VA_ARGS__); !checked) { \
    return std::unexpected(checked.error());                        \
  }

// Runs fn on the game thread, or skips when the engine hasn't ticked (the title screen).
template <typename Fn>
static Outcome on_game_thread(Fn fn) {
  if (!ue::game_thread_ready()) return skipped("the engine hasn't ticked yet (load a save)");
  Outcome outcome = passed();
  const Result<void> ran =
      ue::run_on_game_thread([&](ue::GameThread game_thread) { outcome = fn(game_thread); }, 30s);
  if (!ran) return std::unexpected(ran.error());
  return outcome;
}

// The build is one the mod knows.
static Outcome build_known(const Call& /*call*/) {
  const build::Build* build = build::detect();
  if (build == nullptr) return fail("the game's build is not a known one");
  return passed();
}

// The signatures find the engine's globals, and they check against the live engine.
static Outcome engine_found(const Call& call) {
  const Result<build::Engine> engine = build::find_engine(call.host());
  if (!engine) return std::unexpected(engine.error());
  const Result<bool> checked = build::check_engine(call.host(), *engine);
  if (!checked) return std::unexpected(checked.error());
  if (!*checked) return skipped("the engine hasn't started");
  return passed();
}

// Name 0 is None, and the first object is /Script/CoreUObject (stock UE 4.18).
static Outcome names(const Call& /*call*/) {
  CVAP_REQUIRE("name 0", std::string("None"), ue::name(0));

  return on_game_thread([](ue::GameThread game_thread) -> Outcome {
    ue::Object first;
    ue::for_each_object(game_thread, [&](ue::Object object) {
      first = object;
      return false;
    });

    CVAP_REQUIRE("the first object's path", std::string("/Script/CoreUObject"), ue::path(first));
    return passed();
  });
}

// Classes by name, their supers and sizes (research/engine.md: AppGameEngine derives from
// GameEngine; UObject is 0x28 bytes in 4.18).
static Outcome classes(const Call& /*call*/) {
  return on_game_thread([](ue::GameThread game_thread) -> Outcome {
    const ue::Class object = ue::find_class(game_thread, "Object");
    const ue::Class game_engine = ue::find_class(game_thread, "GameEngine");
    const ue::Class app_game_engine = ue::find_class(game_thread, "AppGameEngine");
    if (!object || !game_engine || !app_game_engine) {
      return fail("Object, GameEngine or AppGameEngine not found");
    }

    CVAP_REQUIRE("AppGameEngine's super", std::string("GameEngine"),
                 ue::object_name(ue::super_class(app_game_engine)));
    CVAP_REQUIRE("Object's size", 0x28, ue::struct_size(object));
    if (!ue::find_instance(game_thread, app_game_engine)) return fail("no AppGameEngine object");
    return passed();
  });
}

// CharacterHelper:IsDying as research/engine.md records it: flags 0x14022401, 9 bytes of
// parameters with the return at 8, a native thunk; on Steam 1.53.93354 its Func is at RVA
// 0xA6C800.
static Outcome functions(const Call& /*call*/) {
  return on_game_thread([](ue::GameThread game_thread) -> Outcome {
    const ue::Function function = ue::find_function(game_thread, "CharacterHelper:IsDying");
    if (!function) return fail("CharacterHelper:IsDying not found");

    const ue::FunctionInfo info = ue::function_info(function);
    CVAP_REQUIRE("IsDying's flags", std::uint32_t{0x14022401}, info.flags);
    CVAP_REQUIRE("IsDying's parameter size", 9, info.parms_size);
    CVAP_REQUIRE("IsDying's return offset", 8, info.return_offset);
    if (info.native == 0) return fail("IsDying has no native thunk");

    const build::Build* build = build::detect();
    if (build != nullptr && std::string_view(build->name) == "Steam 1.53.93354") {
      const memory::Address image = memory::address(GetModuleHandleW(nullptr));
      CVAP_REQUIRE("IsDying's Func RVA", memory::Address{0xA6C800}, info.func - image);
    }
    return passed();
  });
}

// A call through ProcessEvent: KismetMathLibrary:Add_IntInt(2, 3) on its default object is 5.
static Outcome call_function(const Call& /*call*/) {
  return on_game_thread([](ue::GameThread game_thread) -> Outcome {
    const ue::Function add = ue::find_function(game_thread, "KismetMathLibrary:Add_IntInt");
    const ue::Class library = ue::find_class(game_thread, "KismetMathLibrary");
    const ue::Object default_object = ue::default_object(game_thread, library);
    if (!add || !default_object) return fail("KismetMathLibrary:Add_IntInt not found");

    ue::Params params(add);
    if (const Result<void> a = params.set("A", std::int32_t{2}); !a)
      return std::unexpected(a.error());
    if (const Result<void> b = params.set("B", std::int32_t{3}); !b)
      return std::unexpected(b.error());

    ue::call(game_thread, default_object, params);
    const Result<std::int32_t> sum = params.return_value<std::int32_t>();
    if (!sum) return std::unexpected(sum.error());

    CVAP_REQUIRE("Add_IntInt(2, 3)", std::int32_t{5}, *sum);
    return passed();
  });
}

// The tick hook runs queued work on the game thread, once a tick.
static Outcome tick(const Call& /*call*/) {
  if (!ue::game_thread_ready()) return skipped("the engine hasn't ticked yet (load a save)");

  const std::uint64_t before = ue::tick_count();
  unsigned long ran_on = 0;
  for (int i = 0; i < 2; ++i) {
    const Result<void> ran =
        ue::run_on_game_thread([&](ue::GameThread) { ran_on = GetCurrentThreadId(); }, 30s);
    if (!ran) return std::unexpected(ran.error());
  }

  CVAP_REQUIRE("the thread the work ran on", ue::game_thread_id(), ran_on);
  if (ue::tick_count() <= before) return fail("the tick count didn't move");
  return passed();
}

// After a hot reload, the game thread works again (the reload itself is task game-test's).
static Outcome reload(const Call& call) {
  if (call.host().generation() == 0) {
    return skipped("no hot reload yet (task game-test reloads first)");
  }

  if (const Result<void> ready = ue::game_thread_ready(); !ready) {
    return fail(
        std::format("after reload {}: {}", call.host().generation(), ready.error().message));
  }

  return ue::run_on_game_thread([](ue::GameThread) {}, 30s).transform([] { return passed(); });
}

#undef CVAP_REQUIRE

struct Suite {
  std::string_view name;
  Outcome (*run)(const Call& call);
};

static constexpr std::array kSuites = {
    Suite{.name = "build", .run = &build_known},   Suite{.name = "engine", .run = &engine_found},
    Suite{.name = "names", .run = &names},         Suite{.name = "classes", .run = &classes},
    Suite{.name = "functions", .run = &functions}, Suite{.name = "call", .run = &call_function},
    Suite{.name = "tick", .run = &tick},           Suite{.name = "reload", .run = &reload},
};

Result<void> run_game_tests(const Call& call) {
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

  call.reply().text(out.c_str());
  return {};
}

}  // namespace cvap::dev
