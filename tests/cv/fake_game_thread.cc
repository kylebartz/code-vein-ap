// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/fake_game_thread.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "doctest/doctest.h"

#include "base/error.h"
#include "ue/game_thread.h"
#include "ue/task_queue.h"
#include "ue/ue.h"

namespace cvap {

namespace {
uint64_t tick = 0;
ue::Object engine;
}  // namespace

namespace ue {

Result<void> QueueOnGameThread(std::string_view name, Job job) {
  test::Jobs().push_back({.name = std::string(name), .job = std::move(job)});
  return {};
}
Result<void> RunOnGameThread(const std::function<void(GameThread)>& fn,
                             std::chrono::milliseconds /*timeout*/) {
  test::OnGameThread(fn);
  return {};
}
uint64_t TickCount() { return tick; }
bool Ticked() { return tick > 0; }
// The tests' own thread is the game thread: the one that first asks.
bool IsGameThread() {
  static const std::thread::id kGame = std::this_thread::get_id();
  return std::this_thread::get_id() == kGame;
}
std::optional<GameThread> GameThread::Current() { return GameThread(); }
Object Engine(GameThread /*game_thread*/) { return engine; }

}  // namespace ue

namespace test {

std::vector<QueuedJob>& Jobs() {
  static std::vector<QueuedJob> jobs;
  return jobs;
}

void SetTick(uint64_t now) { tick = now; }
void SetEngine(ue::Object object) { engine = object; }

void OnGameThread(const std::function<void(ue::GameThread)>& fn) {
  ue::TaskQueue queue;
  queue.RunQueued();
  REQUIRE(queue.Run(fn, std::chrono::seconds(1)));
}

void RunJobs(int steps) {
  OnGameThread([steps](ue::GameThread game_thread) {
    for (int done = 0; !Jobs().empty() && (steps < 0 || done < steps); ++done) {
      QueuedJob queued = std::move(Jobs().front());
      Jobs().erase(Jobs().begin());
      if (queued.job(game_thread) == ue::Step::kMore) Jobs().push_back(std::move(queued));
    }
  });
}

}  // namespace test

}  // namespace cvap
