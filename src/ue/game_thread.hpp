// The game thread: a hook on the engine's per-frame tick, and a queue of work to run there.
//
// The hook is the engine object's Tick (vtable slot from build/; on Steam 1.53.93354 the game's
// UAppGameEngine::Tick, which calls UGameEngine::Tick: research/engine.md). The engine object
// only exists a while after the mod starts, so start() waits for it on a thread of its own and
// hooks it then. Everything that touches game objects runs through run(), on the game thread,
// after the first tick.
#pragma once

#include <cstdint>
#include <functional>

#include <gml/mod.hpp>

namespace cvap::ue {

// Starts waiting for the engine object, hooking its vtable slot `tick_slot` when it appears.
void start_game_thread(const gml::mod::Host& host, int tick_slot);

// Stops waiting and fails the work still queued. Call from on_shutdown; the host removes the
// hook afterwards.
void stop_game_thread();

// True once the hooked tick has run (lookups before the engine's first tick are not safe).
bool ticked();

// Ticks seen since the hook went in, and the thread they ran on (0 before the first): for the
// freeze watchdog (dev/diagnostics.hpp).
std::uint64_t tick_count();
unsigned long game_thread_id();

// Runs fn on the game thread at the next tick and waits for it to finish, at most timeout_ms.
// False if it didn't run: no tick within the time, or the mod is stopping. fn must not wait for
// another thread that might be waiting for the game thread.
bool run_on_game_thread(const std::function<void()>& fn, unsigned timeout_ms);

}  // namespace cvap::ue
