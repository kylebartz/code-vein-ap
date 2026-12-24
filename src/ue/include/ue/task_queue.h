// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The queue of work for the game thread (game_thread.h): one thread runs it (the game thread, at
// each tick), others put work in it and wait, or queue a job and go on. Each tick it runs work in
// order until its time budget is used, and carries the rest to the next tick; a long job is given
// as steps, each one short, and goes to the back after each step so that it doesn't hold up the
// rest (docs/standards/performance.md). Portable, so the unit tests run it under ThreadSanitizer.
#ifndef SRC_UE_INCLUDE_UE_TASK_QUEUE_H_
#define SRC_UE_INCLUDE_UE_TASK_QUEUE_H_

#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>

#include "base/error.h"
#include "base/timing.h"
#include "ue/game_thread.h"

namespace cvap::ue {

// How much of a tick the queue may use (docs/standards/performance.md: 2 ms, 12% of a 16.7 ms
// frame). It starts no new step once the budget is used, but always runs one step per tick.
inline constexpr std::chrono::milliseconds kTickBudget{2};

// Outside an anonymous namespace: shared_ptr<Task> puts its name in the DLL, and anonymous names
// depend on the build folder (README, "Releases").
struct Task;

class TaskQueue {
 public:
  using Clock = std::function<timing::Clock::time_point()>;

  // `clock` tells the time the budget is measured with (a test gives a fake one).
  explicit TaskQueue(
      timing::nanoseconds budget = kTickBudget, Clock clock = [] { return timing::Clock::now(); });

  // On the thread that runs the queue, once per tick: runs queued work in order, each step with a
  // GameThread token, until the budget is used, and leaves the rest for the next call. The first
  // call makes this the queue's thread.
  void RunQueued();

  // Runs fn on the queue's thread as one step and waits for it to finish, at most `timeout` for it
  // to start. On the queue's thread itself, runs it at once. Fails if it didn't start in time, if
  // the queue is closed, or if fn threw (logged).
  [[nodiscard]] Result<void> Run(const std::function<void(GameThread)>& fn,
                                 std::chrono::milliseconds timeout);

  // Queues `job` and returns: it runs at a later tick, never at once, even on the queue's thread
  // (a hook's observer queues its heavier work this way). `name` (a literal) names it in `perf`
  // and the log. Fails if the queue is closed. A job that throws is logged and dropped.
  [[nodiscard]] Result<void> Queue(std::string_view name, Job job);

  // What the queue did since the last Take (or since it was made); Take starts again.
  [[nodiscard]] QueueSummary Peek() const;
  [[nodiscard]] QueueSummary Take();

  // Fails the work a caller waits for, drops the queued jobs, and refuses new work until Open().
  // For OnShutdown.
  void Close();

  // Takes work again after Close().
  void Open();

 private:
  // Runs one step of `task` (popped from the queue, marked running) and puts it back at the end if
  // it has more.
  void RunStep(const std::shared_ptr<Task>& task);

  timing::nanoseconds budget_;
  Clock clock_;
  mutable std::mutex mutex_;  // guards everything below and every Task's state
  std::condition_variable changed_;
  std::deque<std::shared_ptr<Task>> queue_;
  bool closed_ = false;
  std::thread::id thread_;
  QueueSummary summary_;
};

}  // namespace cvap::ue

#endif  // SRC_UE_INCLUDE_UE_TASK_QUEUE_H_
