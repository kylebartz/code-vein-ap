// code-vein-ap: the client mod. A DLL exporting the hot-reload contract (gml_mod_init and
// gml_mod_shutdown), so whatever loads it may also unload and reload it while the game runs.
#include <windows.h>
#include <psapi.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include <gml/mod.hpp>

#include "build/build.hpp"
#ifdef CVAP_DEV
#include "dev/diagnostics.hpp"
#endif
#include "ue/dump.hpp"
#include "ue/game_thread.hpp"
#include "ue/ue.hpp"

// static rather than an anonymous namespace: the commands' lambdas go into std::function, whose
// type names end up in the DLL, and anonymous namespaces put a hash of the build folder in them
// (README, "Releases").
namespace cvap {

static cvap::build::Engine engine;

// `classes`: every class the load guard lets through, on the game thread.
static void list_classes(const gml::mod::Reply& reply) {
  if (!cvap::ue::ticked()) {
    return reply.text(
        "error: the engine hasn't ticked yet (it doesn't at the title screen: load a save)\n");
  }
  std::string lines;
  int classes = 0;
  int skipped = 0;
  const bool ran = cvap::ue::run_on_game_thread(
      [&] {
        skipped = cvap::ue::for_each_object([&](cvap::ue::Object object) {
          if (cvap::ue::is_class(object)) {
            lines += cvap::ue::path(object);
            lines += '\n';
            ++classes;
          }
          return true;
        });
      },
      30000);
  if (!ran) return reply.text("error: the game thread didn't run it (no engine tick yet?)\n");
  reply.print("%d classes; the load guard left out %d objects\n", classes, skipped);
  reply.text(lines.c_str());
}

// The native IsDying, found by reflection and hooked by `player`: counts the calls the game makes.
using ExecFn = void (*)(cvap::ue::Object context, void* stack, void* result);
static ExecFn original_is_dying = nullptr;
static std::atomic<unsigned> is_dying_calls{0};
static std::uintptr_t is_dying_hooked = 0;

static void is_dying_detour(cvap::ue::Object context, void* stack, void* result) {
  ++is_dying_calls;
  original_is_dying(context, stack, result);
}

// `player`: the player pawn, and CharacterHelper:IsDying called on it by name through
// ProcessEvent, its native thunk hooked to count calls (the call itself is one of them).
static void show_player(const gml::mod::Host& host, const gml::mod::Reply& reply) {
  namespace ue = cvap::ue;
  if (!ue::ticked()) return reply.text("error: the engine hasn't ticked yet (load a save)\n");
  ue::Object function = 0;
  ue::FunctionInfo info;
  // Finding the function and its native thunk: on the game thread, then hooked from here.
  ue::run_on_game_thread(
      [&] {
        function = ue::find_function("CharacterHelper:IsDying");
        if (function) info = ue::function_info(function);
      },
      30000);
  if (!function || !info.native) return reply.text("error: no native CharacterHelper:IsDying\n");
  if (!is_dying_hooked) {
    if (!host.hook(reinterpret_cast<void*>(info.native), &is_dying_detour, &original_is_dying)) {
      return reply.text("error: hooking IsDying's native function failed\n");
    }
    is_dying_hooked = info.native;
  }
  const unsigned before = is_dying_calls;
  std::string player = "None";
  bool called = false;
  bool dying = false;
  const bool ran = ue::run_on_game_thread(
      [&] {
        const ue::Object helper = ue::find_class("CharacterHelper");
        const ue::Object pawn = ue::find_instance(ue::find_class("BP_Player_C"));
        if (!helper || !pawn) return;
        player = ue::path(pawn);
        const int target = ue::property_offset(function, "target");
        if (target < 0 || info.return_offset < 0) return;
        std::vector<unsigned char> params(info.parms_size);
        std::memcpy(params.data() + target, &pawn, sizeof pawn);
        ue::call(ue::default_object(helper), function, params.data());
        dying = params[info.return_offset] != 0;
        called = true;
      },
      30000);
  if (!ran) return reply.text("error: the game thread didn't run it\n");
  reply.print("player %s\n", player.c_str());
  if (!called) return reply.text("error: no player pawn (or IsDying's parameters changed)\n");
  reply.print("CharacterHelper:IsDying(player) = %s\n", dying ? "true" : "false");
  reply.print("native IsDying at %p hooked: %u call(s) during this one, %u since the hook\n",
              reinterpret_cast<void*>(is_dying_hooked), is_dying_calls - before,
              static_cast<unsigned>(is_dying_calls));
}

// Development commands, sent through the hot-reload host's port (`task host -- <command>`).
// They run on the host's thread; anything touching game objects goes to the game thread.
// NOLINTNEXTLINE(bugprone-exception-escape) -- debt: the entry boundary catches it (#40)
static bool on_command(std::string_view line, const gml::mod::Reply& reply) {
  const gml::mod::Host& host = gml::mod::host();
  if (line == "engine") {
    // Finds the entry points again and checks them against the live engine (details in the log).
    const cvap::build::Build* build = cvap::build::detect();
    cvap::build::Engine found_now;
    const bool found = cvap::build::find_engine(host, found_now);
    const bool checked = found && cvap::build::check_engine(host, found_now);
    const char* state = "not all found (see `log`)";
    if (checked) {
      state = "checked against the live engine";
    } else if (found) {
      state = "found, but the live check failed (see `log`)";
    }
    reply.print("build %s\ngnames %p\nguobjectarray %p\nprocess_event %p\n%s\n%s\n",
                build ? build->name : "unknown", static_cast<void*>(found_now.gnames),
                found_now.guobjectarray, found_now.process_event, state,
                cvap::ue::ticked() ? "the engine ticks (game-thread hook in place)"
                                   : "no engine tick seen yet");
    return true;
  }
  if (line == "classes") {
    list_classes(reply);
    return true;
  }
  if (line == "dump") {
    // Every type, for tools/sdk_diff.py (README, "Development").
    if (!cvap::ue::ticked()) {
      return reply.text("error: the engine hasn't ticked yet (load a save)\n"), true;
    }
    std::string text;
    if (!cvap::ue::run_on_game_thread([&] { text = cvap::ue::dump_types(); }, 60000)) {
      return reply.text("error: the game thread didn't run it\n"), true;
    }
    reply.text(text.c_str());
    return true;
  }
#ifdef CVAP_DEV
  // Deliberate failures, to test the diagnostics: `hang <seconds>` blocks the game thread,
  // `crash` writes to address 0 on it (the game crashes).
  if (line.starts_with("hang ")) {
    const int seconds = std::atoi(std::string(line.substr(5)).c_str());
    if (seconds <= 0 || seconds > 120) return reply.text("error: hang 1 to 120 (seconds)\n"), true;
    const bool ran = cvap::ue::run_on_game_thread(
        // NOLINTNEXTLINE(bugprone-unsafe-functions) -- dev command; to the dev layer in #41
        [seconds] { Sleep(static_cast<DWORD>(seconds) * 1000); }, (seconds + 10) * 1000U);
    reply.print(ran ? "the game thread slept %d s\n" : "error: the game thread didn't run it\n",
                seconds);
    return true;
  }
  if (line == "crash") {
    host.error("crash: writing to address 0 on the game thread, as asked");
    cvap::ue::run_on_game_thread(
        // NOLINTNEXTLINE(clang-analyzer-core.NullDereference) -- the crash this command is for
        [] { *static_cast<volatile int*>(nullptr) = 1; }, 10000);
    return reply.text("error: the game thread didn't run it\n"), true;
  }
#endif
  if (line == "player") {
    show_player(host, reply);
    return true;
  }
  return false;
}

static bool on_init(gml::mod::Host& host) {
  host.info("code-vein-ap " CVAP_VERSION " loaded (generation %u, pid %lu)", host.generation(),
            GetCurrentProcessId());

  MODULEINFO game{};
  if (GetModuleInformation(GetCurrentProcess(), GetModuleHandleW(nullptr), &game, sizeof game)) {
    host.info("game image at %p, %lu bytes", game.lpBaseOfDll, game.SizeOfImage);
  }

  // The engine's entry points. On the first load the engine may not have started yet; a reload
  // later checks them against the live engine.
  if (!cvap::build::find_engine(host, engine)) return true;  // logged; nothing else can work
  cvap::build::check_engine(host, engine);
  cvap::ue::set_globals({.gnames = engine.gnames,
                         .guobjectarray = engine.guobjectarray,
                         .process_event_slot = engine.process_event_slot});
  cvap::ue::start_game_thread(host, engine.engine_tick_slot);
#ifdef CVAP_DEV
  cvap::dev::start_diagnostics(host);
#endif
  host.on_command(&on_command);
  return true;
}

static void on_shutdown() {
  // Stops the thread waiting for the engine and fails queued work. The host removes the hooks
  // (the tick hook too) after this returns.
#ifdef CVAP_DEV
  cvap::dev::stop_diagnostics();
#endif
  cvap::ue::stop_game_thread();
  is_dying_hooked = 0;
}

}  // namespace cvap

GML_MOD(cvap::on_init, cvap::on_shutdown)
