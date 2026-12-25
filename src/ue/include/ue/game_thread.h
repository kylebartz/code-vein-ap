// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The game thread: a hook on the engine's per-frame tick, and a queue of work to run there.
//
// The hook is the engine object's Tick (vtable slot from build/; on Steam 1.53.93354 the game's
// UAppGameEngine::Tick, which calls UGameEngine::Tick: research/engine.md). The engine object
// only exists a while after the mod starts, so StartGameThread() waits for it on a thread of
// its own and hooks it then. Everything that touches game objects runs through
// RunOnGameThread() (which waits) or QueueOnGameThread() (which doesn't), on the game thread,
// after the first tick, within the queue's budget per tick (task_queue.h).
#ifndef SRC_UE_INCLUDE_UE_GAME_THREAD_H_
#define SRC_UE_INCLUDE_UE_GAME_THREAD_H_

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include "gml/mod.h"

#include "base/error.h"
#include "base/timing.h"

namespace cvap::ue {

// Proof that the code holding it runs on the game thread, where reading and calling game objects
// is safe (docs/standards/threads.md). The tick and its queue supply tokens to their jobs.
// Native calls can obtain one after checking the calling thread.
class GameThread {
 public:
  // std-exception: threads -- native save guards need a checked token even after hot reload
  // closes the queue while a snapshot is being prepared.
  [[nodiscard]] static std::optional<GameThread> Current();

  // Dev builds stop the game if a token is used on another thread.
  void Check() const {
#ifdef CVAP_DEV
    if (std::this_thread::get_id() != made_on_) {
      gml::mod::CurrentHost().Error("game thread: a GameThread token was used on another thread");
      std::abort();
    }
#endif
  }

 private:
  GameThread() = default;
  // game_thread.cc's queue; the unit tests define their own.
  friend class GameThreadAccess;
#ifdef CVAP_DEV
  decltype(std::this_thread::get_id()) made_on_ = std::this_thread::get_id();
#endif
};

// What runs once per load of the DLL, at the engine's first tick and before the work queued for it:
// where the game layer resolves its declarations and installs its hooks. A failure is logged.
using FirstTick = Result<void> (*)(GameThread game_thread);

// What runs at every engine tick from the first on, after the first-tick function and before the
// queued work: what must happen once a tick, which a job can't do (a job that has more steps runs
// again in the same tick until the budget is used). It must cost O(1) (docs/standards/
// performance.md); it is timed with the rest of the tick's work. It reports its own failures: one
// that repeated would be a line every frame.
using EveryTick = void (*)(GameThread game_thread);

// Starts waiting for the engine object, hooking its vtable slot `tick_slot` when it appears; the
// first tick after that calls `first_tick`, and every tick `every_tick`.
void StartGameThread(const gml::mod::Host& host, int tick_slot, FirstTick first_tick,
                     EveryTick every_tick);

// Closes the queue, discards waiting jobs and waits for running tick callbacks and queue steps.
// Call from OnShutdown, before stopping what those functions started. The host removes the hook
// afterwards.
void StopGameThread();

// How long this load's first tick took (resolving the declarations, installing the hooks), for its
// budget (docs/standards/performance.md); nothing before it has run. The frame and the mod's tick
// work are registered with base/timing.h for the `perf` command.
[[nodiscard]] std::optional<std::chrono::nanoseconds> FirstTickDuration();

// True once the hooked tick has run (lookups before the engine's first tick are not safe).
[[nodiscard]] bool Ticked();

// Ticks seen since the hook went in, and the thread they ran on (0 before the first): for the
// freeze watchdog (dev/diagnostics.h).
[[nodiscard]] uint64_t TickCount();
[[nodiscard]] uint32_t GameThreadId();
[[nodiscard]] bool IsGameThread();

// Succeeds once work can run on the game thread: the engine has ticked and the mod isn't
// stopping. The error is RunOnGameThread's.
[[nodiscard]] Result<void> GameThreadReady();

// Runs fn on the game thread at the next tick (at once if called there) and waits for it to
// finish, at most `timeout`. Fails if the engine hasn't ticked yet, if fn didn't run within the
// time or the mod is stopping, or if fn threw. fn must not wait for another thread that might be
// waiting for the game thread.
[[nodiscard]] Result<void> RunOnGameThread(const std::function<void(GameThread)>& fn,
                                           std::chrono::milliseconds timeout);

// What a step of a job says when it returns: done, or more to do, at a later step.
enum class Step : uint8_t { kDone, kMore };

// A job for the game thread: called once per step until it says kDone. Each step should take well
// under the queue's budget per tick (docs/standards/performance.md); one that doesn't still runs
// to its end, and counts as a long step.
using Job = std::function<Step(GameThread)>;

// Queues `job` (named by `name`, a literal, in `perf` and the log) to run on the game thread in
// steps within the queue's budget per tick, and returns without waiting; from the game thread
// too, where it never runs at once: this is how a hook's observer hands off what is heavier than
// recording (docs/standards/performance.md). Fails if the engine hasn't ticked yet or the mod is
// stopping, which drops the jobs still queued.
[[nodiscard]] Result<void> QueueOnGameThread(std::string_view name, Job job);

// What the queue did since the last Take, for the `perf` command and the `performance` suite.
struct QueueSummary {
  uint64_t ticks = 0;                   // ticks that ran any work
  uint64_t steps = 0;                   // steps run in them
  uint64_t most_steps = 0;              // the most steps in one tick
  uint64_t carried = 0;                 // ticks that used their budget and left work for the next
  timing::nanoseconds worst_tick{0};    // the queue's time in one tick
  timing::nanoseconds longest_wait{0};  // from queued to a job's first step
  // The mod's queued jobs (QueueOnGameThread), not the work a caller waits for (RunOnGameThread:
  // the commands and the suites):
  // their longest step, the job's name, and how many steps ran over the budget.
  timing::nanoseconds longest_step{0};
  std::string longest_step_job;
  uint64_t long_steps = 0;
};

// What the game thread's queue did since the last TakeQueueSummary (Peek doesn't start again).
[[nodiscard]] QueueSummary PeekQueueSummary();
[[nodiscard]] QueueSummary TakeQueueSummary();

}  // namespace cvap::ue

#endif  // SRC_UE_INCLUDE_UE_GAME_THREAD_H_
