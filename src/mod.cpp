// code-vein-ap: the client mod. A DLL exporting the mod-hot-reload contract (mhr_mod_init and
// mhr_mod_shutdown), so whatever loads it may also unload and reload it while the game runs.
#include <windows.h>
#include <psapi.h>

#include <mhr/mod.hpp>

namespace {

bool on_init(mhr::Host& host) {
  host.info("code-vein-ap " CVAP_VERSION " loaded (generation %u, pid %lu)", host.generation(),
            GetCurrentProcessId());

  MODULEINFO game{};
  if (GetModuleInformation(GetCurrentProcess(), GetModuleHandleW(nullptr), &game, sizeof game)) {
    host.info("game image at %p, %lu bytes", game.lpBaseOfDll, game.SizeOfImage);
  }
  return true;
}

void on_shutdown() {
  // Nothing to undo yet: the mod starts no threads and patches nothing by hand. Hooks made
  // through the host are removed by the host.
}

}  // namespace

MHR_MOD(on_init, on_shutdown)
