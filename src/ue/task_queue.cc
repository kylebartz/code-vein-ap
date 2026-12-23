// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/task_queue.h"

#include <chrono>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#include "base/entry.h"
#include "base/error.h"
#include "ue/game_thread.h"
#include "ue/game_thread_access.h"

namespace cvap::ue {

enum class TaskState : uint8_t { kQueued, kRunning, kDone, kFailed, kAbandoned };

struct Task {
  std::function<void(GameThread)> fn;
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

void TaskQueue::RunQueued() {
  for (;;) {
    std::shared_ptr<Task> task;
    {
      const std::scoped_lock lock(mutex_);
      thread_ = std::this_thread::get_id();
      if (queue_.empty()) return;
      task = std::move(queue_.front());
      queue_.pop_front();
      if (task->state != TaskState::kQueued) continue;  // abandoned by a caller that gave up
      task->state = TaskState::kRunning;
    }

    const bool ok =
        entry::Run("game thread: queued work", [&] { task->fn(GameThreadAccess::Token()); });

    {
      const std::scoped_lock lock(mutex_);
      task->state = ok ? TaskState::kDone : TaskState::kFailed;
    }
    changed_.notify_all();
  }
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
  task->fn = fn;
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
