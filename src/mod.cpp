// code-vein-ap: the client mod. A DLL exporting the hot-reload contract (gml_mod_init and
// gml_mod_shutdown), so whatever loads it may also unload and reload it while the game runs.
#include <windows.h>
#include <psapi.h>

#include <gml/mod.hpp>
#include <string>
#include <string_view>

#include "build/build.hpp"
#include "ue/game_thread.hpp"
#include "ue/ue.hpp"

namespace {

cvap::build::Engine engine;

// `classes`: every class the load guard lets through, on the game thread.
void list_classes(const gml::mod::Reply& reply) {
  if (!cvap::ue::ticked()) {
    return reply.text(
        "error: the engine hasn't ticked yet (it doesn't at the title screen: load a save)\n");
  }
  std::string lines;
  int classes = 0, skipped = 0;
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

// Development commands, sent through the hot-reload host's port (`task host -- <command>`).
// They run on the host's thread; anything touching game objects goes to the game thread.
bool on_command(std::string_view line, const gml::mod::Reply& reply) {
  const gml::mod::Host& host = gml::mod::host();
  if (line == "engine") {
    // Finds the entry points again and checks them against the live engine (details in the log).
    const cvap::build::Build* build = cvap::build::detect();
    cvap::build::Engine found_now;
    bool found = cvap::build::find_engine(host, found_now);
    bool checked = found && cvap::build::check_engine(host, found_now);
    reply.print("build %s\ngnames %p\nguobjectarray %p\nprocess_event %p\n%s\n%s\n",
                build ? build->name : "unknown", static_cast<void*>(found_now.gnames),
                found_now.guobjectarray, found_now.process_event,
                checked ? "checked against the live engine"
                : found ? "found, but the live check failed (see `log`)"
                        : "not all found (see `log`)",
                cvap::ue::ticked() ? "the engine ticks (game-thread hook in place)"
                                   : "no engine tick seen yet");
    return true;
  }
  if (line == "classes") {
    list_classes(reply);
    return true;
  }
  return false;
}

bool on_init(gml::mod::Host& host) {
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
  cvap::ue::set_globals({engine.gnames, engine.guobjectarray});
  cvap::ue::start_game_thread(host, engine.engine_tick_slot);
  host.on_command(&on_command);
  return true;
}

void on_shutdown() {
  // Stops the thread waiting for the engine and fails queued work. The host removes the hooks
  // (the tick hook too) after this returns.
  cvap::ue::stop_game_thread();
}

}  // namespace

GML_MOD(on_init, on_shutdown)
