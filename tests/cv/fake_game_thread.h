// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The game thread's queue, faked for cv/'s tests: game_thread.cc hooks the engine's tick, which a
// test has none of. ue::QueueOnGameThread keeps each job here until the test runs it, and
// ue::TickCount gives the tick the test set.
#ifndef TESTS_CV_FAKE_GAME_THREAD_H_
#define TESTS_CV_FAKE_GAME_THREAD_H_

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::test {

struct QueuedJob {
  std::string name;
  ue::Job job;
};

// The jobs queued and not run yet.
std::vector<QueuedJob>& Jobs();
// What ue::TickCount() gives from now on.
void SetTick(uint64_t now);
// What ue::Engine() returns while the fixture is active.
void SetEngine(ue::Object object);

// Runs fn with a GameThread token: on this thread, as the queue's own.
void OnGameThread(const std::function<void(ue::GameThread)>& fn);
// Runs jobs in production's round-robin order. A negative limit drains the queue.
void RunJobs(int steps = -1);

}  // namespace cvap::test

#endif  // TESTS_CV_FAKE_GAME_THREAD_H_
