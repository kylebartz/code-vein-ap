// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The queue of work for the game thread (game_thread.h): one thread runs it (the game thread, at
// each tick), others put work in it and wait. Portable, so the unit tests run it under
// ThreadSanitizer.
#ifndef SRC_UE_INCLUDE_UE_TASK_QUEUE_H_
#define SRC_UE_INCLUDE_UE_TASK_QUEUE_H_

#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include "base/error.h"
#include "ue/game_thread.h"

namespace cvap::ue {

// Outside an anonymous namespace: shared_ptr<Task> puts its name in the DLL, and anonymous names
// depend on the build folder (README, "Releases").
struct Task;

class TaskQueue {
 public:
  // On the thread that runs the queue: runs the work queued so far, each with a GameThread token.
  // The first call makes this the queue's thread.
  void RunQueued();

  // Runs fn on the queue's thread and waits for it to finish, at most `timeout` for it to start.
  // On the queue's thread itself, runs it at once. Fails if it didn't start in time, if the queue
  // is closed, or if fn threw (logged).
  [[nodiscard]] Result<void> Run(const std::function<void(GameThread)>& fn,
                                 std::chrono::milliseconds timeout);

  // Fails the work still queued and every Run() until Open(). For OnShutdown.
  void Close();

  // Takes work again after Close().
  void Open();

 private:
  std::mutex mutex_;  // guards everything below and every Task's state
  std::condition_variable changed_;
  std::deque<std::shared_ptr<Task>> queue_;
  bool closed_ = false;
  std::thread::id thread_;
};

}  // namespace cvap::ue

#endif  // SRC_UE_INCLUDE_UE_TASK_QUEUE_H_
