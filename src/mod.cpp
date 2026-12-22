// code-vein-ap: the client mod. A DLL exporting the hot-reload contract (gml_mod_init and
// gml_mod_shutdown), so whatever loads it may also unload and reload it while the game runs.
#include <windows.h>
#include <psapi.h>

#include <gml/mod.hpp>
#include <string_view>

#include "build/build.hpp"

namespace {

// Development commands, sent through the hot-reload host's port (`task host -- <command>`).
// They run on the host's thread, not the game's.
bool on_command(std::string_view line, const gml::mod::Reply& reply) {
  const gml::mod::Host& host = gml::mod::host();
  if (line == "engine") {
    // Finds the entry points again and checks them against the live engine (details in the log).
    const cvap::build::Build* build = cvap::build::detect();
    cvap::build::Engine engine;
    bool found = cvap::build::find_engine(host, engine);
    bool checked = found && cvap::build::check_engine(host, engine);
    reply.print("build %s\ngnames %p\nguobjectarray %p\nprocess_event %p\n%s\n",
                build ? build->name : "unknown", static_cast<void*>(engine.gnames),
                engine.guobjectarray, engine.process_event,
                checked ? "checked against the live engine"
                : found ? "found, but the live check failed (see `log`)"
                        : "not all found (see `log`)");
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
  cvap::build::Engine engine;
  if (cvap::build::find_engine(host, engine)) cvap::build::check_engine(host, engine);
  host.on_command(&on_command);
  return true;
}

void on_shutdown() {
  // Nothing to undo yet: the mod starts no threads and patches nothing by hand. Hooks made
  // through the host are removed by the host.
}

}  // namespace

GML_MOD(on_init, on_shutdown)
