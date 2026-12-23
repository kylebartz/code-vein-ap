#include "ue/task_queue.hpp"

#include <chrono>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#include "base/entry.hpp"
#include "base/error.hpp"
#include "game_thread_access.hpp"
#include "ue/game_thread.hpp"

namespace cvap::ue {

enum class TaskState : std::uint8_t { kQueued, kRunning, kDone, kFailed, kAbandoned };

struct Task {
  std::function<void(GameThread)> fn;
  TaskState state = TaskState::kQueued;
};

namespace {

Error closed() { return {"the mod is stopping"}; }
Error timed_out(std::chrono::milliseconds timeout) {
  const bool seconds = timeout >= std::chrono::seconds(1);
  return {std::format("the game thread didn't run it within {} {}",
                      seconds ? timeout.count() / 1000 : timeout.count(), seconds ? "s" : "ms")};
}
Error threw() { return {"the game thread's work failed (see `log`)"}; }

bool finished(TaskState state) {
  return state != TaskState::kQueued && state != TaskState::kRunning;
}

}  // namespace

void TaskQueue::run_queued() {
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
        entry::run("game thread: queued work", [&] { task->fn(GameThreadAccess::token()); });

    {
      const std::scoped_lock lock(mutex_);
      task->state = ok ? TaskState::kDone : TaskState::kFailed;
    }
    changed_.notify_all();
  }
}

Result<void> TaskQueue::run(const std::function<void(GameThread)>& fn,
                            std::chrono::milliseconds timeout) {
  std::unique_lock lock(mutex_);
  if (closed_) return std::unexpected(closed());
  if (std::this_thread::get_id() == thread_) {  // already there: waiting would never end
    lock.unlock();
    if (!entry::run("game thread: work", [&] { fn(GameThreadAccess::token()); })) {
      return std::unexpected(threw());
    }
    return {};
  }

  auto task = std::make_shared<Task>();
  task->fn = fn;
  queue_.push_back(task);

  changed_.wait_for(lock, timeout, [&] { return finished(task->state); });
  if (task->state == TaskState::kQueued) task->state = TaskState::kAbandoned;
  // Once it runs it uses the caller's references: wait for it to finish whatever the timeout.
  changed_.wait(lock, [&] { return task->state != TaskState::kRunning; });

  switch (task->state) {
    case TaskState::kDone:
      return {};
    case TaskState::kFailed:
      return std::unexpected(threw());
    default:
      return std::unexpected(closed_ ? closed() : timed_out(timeout));
  }
}

void TaskQueue::close() {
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

void TaskQueue::open() {
  const std::scoped_lock lock(mutex_);
  closed_ = false;
}

}  // namespace cvap::ue
