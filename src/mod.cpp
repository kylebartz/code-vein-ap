// code-vein-ap: the client mod. A DLL exporting the hot-reload contract (gml_mod_init and
// gml_mod_shutdown), so whatever loads it may also unload and reload it while the game runs.
// This file only wires the layers together (docs/ARCHITECTURE.md).
#include <windows.h>

#include <expected>

#include <gml/mod.hpp>

#include "base/entry.hpp"
#include "base/error.hpp"
#include "build/build.hpp"
#ifdef CVAP_DEV
#include "dev/commands.hpp"
#include "dev/diagnostics.hpp"
#endif
#include "ue/game_thread.hpp"
#include "ue/ue.hpp"

namespace cvap {

// The engine's entry points, then the game thread on them, then (dev) the diagnostics and the
// commands. On the first load the engine may not have started yet; a reload later checks the
// entry points against the live engine.
static Result<void> start(const gml::mod::Host& host) {
  host.info("code-vein-ap " CVAP_VERSION " loaded (generation %u, pid %lu)", host.generation(),
            GetCurrentProcessId());

  const Result<build::Engine> engine = build::find_engine(host);
  if (!engine) return std::unexpected(engine.error());  // nothing else can work
  if (const Result<bool> checked = build::check_engine(host, *engine); !checked) {
    host.error("%s", checked.error().message.c_str());  // the mod carries on: it may still work
  }

  ue::set_globals({.gnames = engine->gnames,
                   .guobjectarray = engine->guobjectarray,
                   .process_event_slot = engine->process_event_slot});
  ue::start_game_thread(host, engine->engine_tick_slot);

#ifdef CVAP_DEV
  dev::start_diagnostics(host);
  dev::start_commands(host);
#endif
  return {};
}

// Stops the threads and fails queued work. The host removes the hooks after this returns.
static void stop() {
#ifdef CVAP_DEV
  dev::stop_commands();
  dev::stop_diagnostics();
#endif
  ue::stop_game_thread();
}

// The mod stays loaded when starting fails, so that a reload can try again.
static bool on_init(gml::mod::Host& host) noexcept {
  entry::run("init", [&] { return start(host); });
  return true;
}

static void on_shutdown() noexcept {
  entry::run("shutdown", [] { stop(); });
}

}  // namespace cvap

GML_MOD(cvap::on_init, cvap::on_shutdown)
