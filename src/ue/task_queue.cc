// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/task_queue.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "base/entry.h"
#include "base/error.h"
#include "base/timing.h"
#include "ue/game_thread.h"
#include "ue/game_thread_access.h"

namespace cvap::ue {

enum class TaskState : uint8_t { kQueued, kRunning, kDone, kFailed, kAbandoned };

struct Task {
  Job job;
  std::string name;  // a queued job's; empty for work a caller waits for
  std::string what;  // how the log names it if it fails
  bool waited = false;
  bool started = false;
  timing::Clock::time_point queued_at;
  TaskState state = TaskState::kQueued;
};

namespace {

Error Closed() { return {"the mod is stopping"}; }
Error TimedOut(std::chrono::milliseconds timeout) {
  const bool seconds = timeout >= std::chrono::seconds(1);
  return {std::format("the game thread didn't run it within {} {}",
                      seconds ? timeout.count() / 1000 : timeout.count(), seconds ? "s" : "ms")};
}
Error Threw() { return {"the game thread's work failed (see `log`)"}; }

bool Finished(TaskState state) {
  return state != TaskState::kQueued && state != TaskState::kRunning;
}

}  // namespace

TaskQueue::TaskQueue(timing::nanoseconds budget, Clock clock)
    : budget_(budget), clock_(std::move(clock)) {}

void TaskQueue::RunQueued() {
  const timing::Clock::time_point start = clock_();
  uint64_t steps = 0;
  bool carried = false;
  for (;;) {
    std::shared_ptr<Task> task;
    {
      const std::scoped_lock lock(mutex_);
      thread_ = std::this_thread::get_id();
      if (queue_.empty()) break;
      if (steps > 0 && clock_() - start >= budget_) {  // the first step always runs
        carried = true;
        break;
      }
      task = std::move(queue_.front());
      queue_.pop_front();
      if (task->state != TaskState::kQueued) continue;  // abandoned by a caller that gave up
      task->state = TaskState::kRunning;
      if (!task->started) {
        task->started = true;
        summary_.longest_wait =
            std::max(summary_.longest_wait, timing::nanoseconds(clock_() - task->queued_at));
      }
    }
    ++steps;
    RunStep(task);
  }
  if (steps == 0) return;

  const std::scoped_lock lock(mutex_);
  ++summary_.ticks;
  summary_.steps += steps;
  summary_.most_steps = std::max(summary_.most_steps, steps);
  if (carried) ++summary_.carried;
  summary_.worst_tick = std::max(summary_.worst_tick, timing::nanoseconds(clock_() - start));
}

void TaskQueue::RunStep(const std::shared_ptr<Task>& task) {
  const timing::Clock::time_point begun = clock_();
  Step step = Step::kDone;
  const bool ok =
      entry::Run(task->what.c_str(), [&] { step = task->job(GameThreadAccess::Token()); });
  const timing::nanoseconds took = clock_() - begun;

  {
    const std::scoped_lock lock(mutex_);
    if (!task->waited) {
      if (took > summary_.longest_step) {
        summary_.longest_step = took;
        summary_.longest_step_job = task->name;
      }
      if (took > budget_) ++summary_.long_steps;
    }
    if (ok && step == Step::kMore && !closed_) {
      task->state = TaskState::kQueued;
      queue_.push_back(task);  // behind the work queued meanwhile
    } else {
      task->state = ok ? TaskState::kDone : TaskState::kFailed;
    }
  }
  changed_.notify_all();
}

Result<void> TaskQueue::Run(const std::function<void(GameThread)>& fn,
                            std::chrono::milliseconds timeout) {
  std::unique_lock lock(mutex_);
  if (closed_) return std::unexpected(Closed());
  if (std::this_thread::get_id() == thread_) {  // already there: waiting would never end
    lock.unlock();
    if (!entry::Run("game thread: work", [&] { fn(GameThreadAccess::Token()); })) {
      return std::unexpected(Threw());
    }
    return {};
  }

  auto task = std::make_shared<Task>();
  task->job = [&fn](GameThread game_thread) {  // fn outlives the task's run: Run waits for it
    fn(game_thread);
    return Step::kDone;
  };
  task->what = "game thread: queued work";
  task->waited = true;
  task->queued_at = clock_();
  queue_.push_back(task);

  changed_.wait_for(lock, timeout, [&] { return Finished(task->state); });
  if (task->state == TaskState::kQueued) task->state = TaskState::kAbandoned;
  // Once it runs it uses the caller's references: wait for it to finish whatever the timeout.
  changed_.wait(lock, [&] { return task->state != TaskState::kRunning; });

  switch (task->state) {
    case TaskState::kDone:
      return {};
    case TaskState::kFailed:
      return std::unexpected(Threw());
    default:
      return std::unexpected(closed_ ? Closed() : TimedOut(timeout));
  }
}

Result<void> TaskQueue::Queue(std::string_view name, Job job) {
  auto task = std::make_shared<Task>();
  task->job = std::move(job);
  task->name = name;
  task->what = std::format("game thread: {}", name);
  task->queued_at = clock_();

  const std::scoped_lock lock(mutex_);
  if (closed_) return std::unexpected(Closed());
  queue_.push_back(std::move(task));
  return {};
}

QueueSummary TaskQueue::Peek() const {
  const std::scoped_lock lock(mutex_);
  return summary_;
}

QueueSummary TaskQueue::Take() {
  const std::scoped_lock lock(mutex_);
  return std::exchange(summary_, {});
}

void TaskQueue::Close() {
  {
    const std::scoped_lock lock(mutex_);
    closed_ = true;
    for (auto& task : queue_) {
      if (task->state == TaskState::kQueued) task->state = TaskState::kAbandoned;
    }
    queue_.clear();
  }
  changed_.notify_all();
}

void TaskQueue::Open() {
  const std::scoped_lock lock(mutex_);
  closed_ = false;
}

}  // namespace cvap::ue
