// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "dev/commands.h"

#include <windows.h>

#include <array>
#include <atomic>
#include <chrono>
#include <expected>
#include <format>
#include <string>
#include <string_view>

#include "gml/mod.h"

#include "base/entry.h"
#include "base/error.h"
#include "build/build.h"
#include "dev/game_tests.h"
#include "dev/registry.h"
#include "ue/dump.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

// static rather than an anonymous namespace: the commands' lambdas go into std::function, whose
// type names end up in the DLL, and anonymous namespaces put a hash of the build folder in them
// (README, "Releases").
namespace cvap::dev {

static Result<void> ShowEngine(const Call& call) {
  const gml::mod::Host& host = call.Host();
  const gml::mod::Reply& reply = call.Reply();

  const build::Build* build = build::Detect();
  const Result<build::Engine> found = build::FindEngine(host);
  const Result<bool> checked = found ? build::CheckEngine(host, *found) : Result<bool>(false);

  const char* state = "not all found (see `log`)";
  if (found && checked && *checked) {
    state = "checked against the live engine";
  } else if (found) {
    state = "found, but the live check failed (see `log`)";
  }
  if (!checked) host.Error("{}", checked.error().message);

  const build::Engine engine = found.value_or(build::Engine{});
  reply.Print(
      "build {}\ngnames {:016X}\nguobjectarray {:016X}\nprocess_event {:016X}\n{}\n{}\n",
      build != nullptr ? build->name : "unknown", engine.gnames, engine.guobjectarray,
      engine.process_event, state,
      ue::Ticked() ? "the engine ticks (game-thread hook in place)" : "no engine tick seen yet");

  if (!found) host.Error("{}", found.error().message);
  return {};
}

static Result<void> ListClasses(const Call& call) {
  std::string lines;
  int classes = 0;
  int skipped = 0;

  const Result<void> ran = ue::RunOnGameThread(
      [&](ue::GameThread game_thread) {
        skipped = ue::ForEachObject(game_thread, [&](ue::Object object) {
          if (ue::IsClass(object)) {
            lines += ue::Path(object);
            lines += '\n';
            ++classes;
          }
          return true;
        });
      },
      std::chrono::seconds(30));
  if (!ran) return ran;

  call.Reply().Print("{} classes; the load guard left out {} objects\n", classes, skipped);
  call.Reply().Text(lines.c_str());
  return {};
}

static Result<void> Dump(const Call& call) {
  std::string text;
  const Result<void> ran =
      ue::RunOnGameThread([&](ue::GameThread game_thread) { text = ue::DumpTypes(game_thread); },
                          std::chrono::seconds(60));
  if (!ran) return ran;
  call.Reply().Text(text.c_str());
  return {};
}

// The native IsDying, found by reflection and hooked by `player`: counts the calls the game makes.
static std::atomic<int> is_dying_calls{0};
static void CountIsDying(void* /*context*/, void* /*stack*/, void* /*result*/) { ++is_dying_calls; }
using IsDyingHook = entry::Hook<void (*)(void* context, void* stack, void* result), &CountIsDying>;

// CharacterHelper:IsDying is called by name through ProcessEvent; the call itself is one of the
// calls the hook counts.
static Result<void> ShowPlayer(const Call& call) {
  const gml::mod::Reply& reply = call.Reply();
  ue::Function function;
  ue::FunctionInfo info;

  // Finding the function and its native thunk: on the game thread, then hooked from here.
  const Result<void> found = ue::RunOnGameThread(
      [&](ue::GameThread game_thread) {
        function = ue::FindFunction(game_thread, "CharacterHelper:IsDying");
        if (function) info = ue::ReadFunctionInfo(function);
      },
      std::chrono::seconds(30));
  if (!found) return found;
  if (!function || info.native == 0) return Fail("no native CharacterHelper:IsDying");

  if (const Result<void> hooked = IsDyingHook::Install(call.Host(), info.native); !hooked) {
    return Fail(std::format("hooking IsDying's native function: {}", hooked.error().message));
  }

  const int before = is_dying_calls;
  std::string player = "None";
  Result<bool> dying = Fail("no player pawn");
  const Result<void> ran = ue::RunOnGameThread(
      [&](ue::GameThread game_thread) {
        const ue::Class helper = ue::FindClass(game_thread, "CharacterHelper");
        const ue::Object pawn =
            ue::FindInstance(game_thread, ue::FindClass(game_thread, "BP_Player_C"));
        if (!helper || !pawn) return;

        player = ue::Path(pawn);
        ue::Params params(function);
        if (const Result<void> set = params.Set("target", pawn); !set) {
          dying = std::unexpected(set.error());
          return;
        }

        ue::Call(game_thread, ue::DefaultObject(game_thread, helper), params);
        dying = params.ReturnValue<bool>();
      },
      std::chrono::seconds(30));
  if (!ran) return ran;

  reply.Print("player {}\n", player);
  if (!dying) return std::unexpected(dying.error());
  reply.Print("CharacterHelper:IsDying(player) = {}\n", *dying);
  reply.Print("native IsDying at {:016X} hooked: {} call(s) during this one, {} since the hook\n",
              IsDyingHook::Target(), is_dying_calls - before, is_dying_calls.load());
  return {};
}

static Result<void> Hang(const Call& call) {
  const int seconds = call.Arguments().Integer(0);
  const Result<void> ran =
      ue::RunOnGameThread([seconds](ue::GameThread) { Sleep(static_cast<DWORD>(seconds) * 1000); },
                          std::chrono::seconds(seconds + 10));
  if (!ran) return ran;

  call.Reply().Print("the game thread slept {} s\n", seconds);
  return {};
}

static Result<void> Crash(const Call& call) {
  call.Host().Error("crash: writing to address 0 on the game thread, as asked");
  const Result<void> ran = ue::RunOnGameThread(
      // NOLINTNEXTLINE(clang-analyzer-core.NullDereference) -- the crash this command is for
      [](ue::GameThread) { *static_cast<volatile int*>(nullptr) = 1; }, std::chrono::seconds(10));
  if (!ran) return ran;
  return Fail("the game thread ran it, and the game is still here");
}

static constexpr std::array kHangArguments = {
    Argument{.name = "seconds", .kind = Argument::Kind::kInteger, .min = 1, .max = 120}};

static constexpr std::array kCommands = {
    Command{.name = "engine",
            .arguments = {},
            .help = "finds the engine's entry points again and checks them against the live engine "
                    "(details in `log`)",
            .needs_game_thread = false,
            .run = &ShowEngine},
    Command{.name = "classes",
            .arguments = {},
            .help = "lists every class the load guard lets through",
            .needs_game_thread = true,
            .run = &ListClasses},
    Command{.name = "dump",
            .arguments = {},
            .help = "every type with its fields, for tools/sdk_diff.py",
            .needs_game_thread = true,
            .run = &Dump},
    Command{.name = "player",
            .arguments = {},
            .help = "the player pawn and CharacterHelper:IsDying called on it, its native "
                    "function hooked to count the calls",
            .needs_game_thread = true,
            .run = &ShowPlayer},
    Command{.name = "hang",
            .arguments = kHangArguments,
            .help = "blocks the game thread for <seconds>, to test the freeze watchdog",
            .needs_game_thread = true,
            .run = &Hang},
    Command{.name = "crash",
            .arguments = {},
            .help = "writes to address 0 on the game thread, to test the exception log: the game "
                    "crashes",
            .needs_game_thread = true,
            .run = &Crash},
    Command{.name = "test",
            .arguments = {},
            .help = "runs the in-game test suites: pass, fail or skip for each (task game-test)",
            .needs_game_thread = false,
            .run = &RunGameTests},
};

static Result<bool> Handle(std::string_view line, const gml::mod::Reply& reply) {
  return Dispatch(kCommands, line, gml::mod::CurrentHost(), reply, &ue::GameThreadReady);
}

void StartCommands(const gml::mod::Host& host) { host.OnCommand(&entry::Command<&Handle>); }

void StopCommands() { IsDyingHook::Forget(); }

}  // namespace cvap::dev
