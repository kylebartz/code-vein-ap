// code-vein-ap: the client mod. A DLL exporting the hot-reload contract (gml_mod_init and
// gml_mod_shutdown), so whatever loads it may also unload and reload it while the game runs.
#include <windows.h>
#include <psapi.h>

#include <gml/mod.hpp>

#include "build/build.hpp"

namespace {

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
  return true;
}

void on_shutdown() {
  // Nothing to undo yet: the mod starts no threads and patches nothing by hand. Hooks made
  // through the host are removed by the host.
}

}  // namespace

GML_MOD(on_init, on_shutdown)
