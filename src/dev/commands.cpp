#include "dev/commands.hpp"

#include <windows.h>

#include <array>
#include <atomic>
#include <chrono>
#include <expected>
#include <format>
#include <string>
#include <string_view>

#include <gml/mod.hpp>

#include "base/entry.hpp"
#include "base/error.hpp"
#include "base/memory.hpp"
#include "build/build.hpp"
#include "dev/game_tests.hpp"
#include "dev/registry.hpp"
#include "ue/dump.hpp"
#include "ue/game_thread.hpp"
#include "ue/ue.hpp"

// static rather than an anonymous namespace: the commands' lambdas go into std::function, whose
// type names end up in the DLL, and anonymous namespaces put a hash of the build folder in them
// (README, "Releases").
namespace cvap::dev {

using namespace std::chrono_literals;

static Result<void> show_engine(const Call& call) {
  const gml::mod::Host& host = call.host();
  const gml::mod::Reply& reply = call.reply();

  const build::Build* build = build::detect();
  const Result<build::Engine> found = build::find_engine(host);
  const Result<bool> checked = found ? build::check_engine(host, *found) : Result<bool>(false);

  const char* state = "not all found (see `log`)";
  if (found && checked && *checked) {
    state = "checked against the live engine";
  } else if (found) {
    state = "found, but the live check failed (see `log`)";
  }
  if (!checked) host.error("%s", checked.error().message.c_str());

  const build::Engine engine = found.value_or(build::Engine{});
  reply.print(
      "build %s\ngnames %p\nguobjectarray %p\nprocess_event %p\n%s\n%s\n",
      build != nullptr ? build->name : "unknown", memory::pointer(engine.gnames),
      memory::pointer(engine.guobjectarray), memory::pointer(engine.process_event), state,
      ue::ticked() ? "the engine ticks (game-thread hook in place)" : "no engine tick seen yet");

  if (!found) host.error("%s", found.error().message.c_str());
  return {};
}

static Result<void> list_classes(const Call& call) {
  std::string lines;
  int classes = 0;
  int skipped = 0;

  const Result<void> ran = ue::run_on_game_thread(
      [&](ue::GameThread game_thread) {
        skipped = ue::for_each_object(game_thread, [&](ue::Object object) {
          if (ue::is_class(object)) {
            lines += ue::path(object);
            lines += '\n';
            ++classes;
          }
          return true;
        });
      },
      30s);
  if (!ran) return ran;

  call.reply().print("%d classes; the load guard left out %d objects\n", classes, skipped);
  call.reply().text(lines.c_str());
  return {};
}

static Result<void> dump(const Call& call) {
  std::string text;
  const Result<void> ran = ue::run_on_game_thread(
      [&](ue::GameThread game_thread) { text = ue::dump_types(game_thread); }, 60s);
  if (!ran) return ran;
  call.reply().text(text.c_str());
  return {};
}

// The native IsDying, found by reflection and hooked by `player`: counts the calls the game makes.
static std::atomic<unsigned> is_dying_calls{0};
static void count_is_dying(void* /*context*/, void* /*stack*/, void* /*result*/) {
  ++is_dying_calls;
}
using IsDyingHook =
    entry::Hook<void (*)(void* context, void* stack, void* result), &count_is_dying>;

// CharacterHelper:IsDying is called by name through ProcessEvent; the call itself is one of the
// calls the hook counts.
static Result<void> show_player(const Call& call) {
  const gml::mod::Reply& reply = call.reply();
  ue::Function function;
  ue::FunctionInfo info;

  // Finding the function and its native thunk: on the game thread, then hooked from here.
  const Result<void> found = ue::run_on_game_thread(
      [&](ue::GameThread game_thread) {
        function = ue::find_function(game_thread, "CharacterHelper:IsDying");
        if (function) info = ue::function_info(function);
      },
      30s);
  if (!found) return found;
  if (!function || info.native == 0) return fail("no native CharacterHelper:IsDying");

  if (const Result<void> hooked = IsDyingHook::install(call.host(), info.native); !hooked) {
    return fail(std::format("hooking IsDying's native function: {}", hooked.error().message));
  }

  const unsigned before = is_dying_calls;
  std::string player = "None";
  Result<bool> dying = fail("no player pawn");
  const Result<void> ran = ue::run_on_game_thread(
      [&](ue::GameThread game_thread) {
        const ue::Class helper = ue::find_class(game_thread, "CharacterHelper");
        const ue::Object pawn =
            ue::find_instance(game_thread, ue::find_class(game_thread, "BP_Player_C"));
        if (!helper || !pawn) return;

        player = ue::path(pawn);
        ue::Params params(function);
        if (const Result<void> set = params.set("target", pawn); !set) {
          dying = std::unexpected(set.error());
          return;
        }

        ue::call(game_thread, ue::default_object(game_thread, helper), params);
        dying = params.return_value<bool>();
      },
      30s);
  if (!ran) return ran;

  reply.print("player %s\n", player.c_str());
  if (!dying) return std::unexpected(dying.error());
  reply.print("CharacterHelper:IsDying(player) = %s\n", *dying ? "true" : "false");
  reply.print("native IsDying at %p hooked: %u call(s) during this one, %u since the hook\n",
              memory::pointer(IsDyingHook::target()), is_dying_calls - before,
              static_cast<unsigned>(is_dying_calls));
  return {};
}

static Result<void> hang(const Call& call) {
  const int seconds = call.arguments().integer(0);
  const Result<void> ran = ue::run_on_game_thread(
      [seconds](ue::GameThread) { Sleep(static_cast<DWORD>(seconds) * 1000); },
      std::chrono::seconds(seconds + 10));
  if (!ran) return ran;

  call.reply().print("the game thread slept %d s\n", seconds);
  return {};
}

static Result<void> crash(const Call& call) {
  call.host().error("crash: writing to address 0 on the game thread, as asked");
  const Result<void> ran = ue::run_on_game_thread(
      // NOLINTNEXTLINE(clang-analyzer-core.NullDereference) -- the crash this command is for
      [](ue::GameThread) { *static_cast<volatile int*>(nullptr) = 1; }, 10s);
  if (!ran) return ran;
  return fail("the game thread ran it, and the game is still here");
}

static constexpr std::array kHangArguments = {
    Argument{.name = "seconds", .kind = Argument::Kind::integer, .min = 1, .max = 120}};

static constexpr std::array kCommands = {
    Command{.name = "engine",
            .arguments = {},
            .help = "finds the engine's entry points again and checks them against the live engine "
                    "(details in `log`)",
            .needs_game_thread = false,
            .run = &show_engine},
    Command{.name = "classes",
            .arguments = {},
            .help = "lists every class the load guard lets through",
            .needs_game_thread = true,
            .run = &list_classes},
    Command{.name = "dump",
            .arguments = {},
            .help = "every type with its fields, for tools/sdk_diff.py",
            .needs_game_thread = true,
            .run = &dump},
    Command{.name = "player",
            .arguments = {},
            .help = "the player pawn and CharacterHelper:IsDying called on it, its native "
                    "function hooked to count the calls",
            .needs_game_thread = true,
            .run = &show_player},
    Command{.name = "hang",
            .arguments = kHangArguments,
            .help = "blocks the game thread for <seconds>, to test the freeze watchdog",
            .needs_game_thread = true,
            .run = &hang},
    Command{.name = "crash",
            .arguments = {},
            .help = "writes to address 0 on the game thread, to test the exception log: the game "
                    "crashes",
            .needs_game_thread = true,
            .run = &crash},
    Command{.name = "test",
            .arguments = {},
            .help = "runs the in-game test suites: pass, fail or skip for each (task game-test)",
            .needs_game_thread = false,
            .run = &run_game_tests},
};

static Result<bool> handle(std::string_view line, const gml::mod::Reply& reply) {
  return dispatch(kCommands, line, gml::mod::host(), reply, &ue::game_thread_ready);
}

void start_commands(const gml::mod::Host& host) { host.on_command(&entry::command<&handle>); }

void stop_commands() { IsDyingHook::forget(); }

}  // namespace cvap::dev
