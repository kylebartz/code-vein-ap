// The game thread: a hook on the engine's per-frame tick, and a queue of work to run there.
//
// The hook is the engine object's Tick (vtable slot from build/; on Steam 1.53.93354 the game's
// UAppGameEngine::Tick, which calls UGameEngine::Tick: research/engine.md). The engine object
// only exists a while after the mod starts, so start_game_thread() waits for it on a thread of
// its own and hooks it then. Everything that touches game objects runs through
// run_on_game_thread(), on the game thread, after the first tick.
#pragma once

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <thread>

#include <gml/mod.hpp>

#include "base/error.hpp"

namespace cvap::ue {

// Proof that the code holding it runs on the game thread, where reading and calling game objects
// is safe (docs/standards/threads.md). Only the task queue makes one; the functions that walk the
// object array or call into the game take it. Dev builds also check the thread it is used on.
class GameThread {
 public:
  // Dev builds: a token used on another thread than the one it was made on stops the game, with
  // a log line.
  void check() const {
#ifdef CVAP_DEV
    if (std::this_thread::get_id() != made_on_) {
      gml::mod::host().error("game thread: a GameThread token was used on another thread");
      std::abort();
    }
#endif
  }

 private:
  GameThread() = default;
  // game_thread.cpp's queue; the unit tests define their own.
  friend class GameThreadAccess;
#ifdef CVAP_DEV
  decltype(std::this_thread::get_id()) made_on_ = std::this_thread::get_id();
#endif
};

// Starts waiting for the engine object, hooking its vtable slot `tick_slot` when it appears.
void start_game_thread(const gml::mod::Host& host, int tick_slot);

// Stops waiting and fails the work still queued. Call from on_shutdown; the host removes the
// hook afterwards.
void stop_game_thread();

// True once the hooked tick has run (lookups before the engine's first tick are not safe).
[[nodiscard]] bool ticked();

// Ticks seen since the hook went in, and the thread they ran on (0 before the first): for the
// freeze watchdog (dev/diagnostics.hpp).
[[nodiscard]] std::uint64_t tick_count();
[[nodiscard]] unsigned long game_thread_id();

// Succeeds once work can run on the game thread: the engine has ticked and the mod isn't
// stopping. The error is run_on_game_thread's.
[[nodiscard]] Result<void> game_thread_ready();

// Runs fn on the game thread at the next tick (at once if called there) and waits for it to
// finish, at most `timeout`. Fails if the engine hasn't ticked yet, if fn didn't run within the
// time or the mod is stopping, or if fn threw. fn must not wait for another thread that might be
// waiting for the game thread.
[[nodiscard]] Result<void> run_on_game_thread(const std::function<void(GameThread)>& fn,
                                              std::chrono::milliseconds timeout);

}  // namespace cvap::ue
