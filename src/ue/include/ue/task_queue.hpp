// The queue of work for the game thread (game_thread.hpp): one thread runs it (the game thread, at
// each tick), others put work in it and wait. Portable, so the unit tests run it under
// ThreadSanitizer.
#pragma once

#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include "base/error.hpp"
#include "ue/game_thread.hpp"

namespace cvap::ue {

// Outside an anonymous namespace: shared_ptr<Task> puts its name in the DLL, and anonymous names
// depend on the build folder (README, "Releases").
struct Task;

class TaskQueue {
 public:
  // On the thread that runs the queue: runs the work queued so far, each with a GameThread token.
  // The first call makes this the queue's thread.
  void run_queued();

  // Runs fn on the queue's thread and waits for it to finish, at most `timeout` for it to start.
  // On the queue's thread itself, runs it at once. Fails if it didn't start in time, if the queue
  // is closed, or if fn threw (logged).
  [[nodiscard]] Result<void> run(const std::function<void(GameThread)>& fn,
                                 std::chrono::milliseconds timeout);

  // Fails the work still queued and every run() until open(). For on_shutdown.
  void close();
  void open();

 private:
  std::mutex mutex_;  // guards everything below and every Task's state
  std::condition_variable changed_;
  std::deque<std::shared_ptr<Task>> queue_;
  bool closed_ = false;
  std::thread::id thread_;
};

}  // namespace cvap::ue
