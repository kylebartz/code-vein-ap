// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/task_queue.h"

#include <atomic>
#include <chrono>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

#include "doctest/doctest.h"

#include "base/error.h"
#include "base/timing.h"
#include "support/fake_host.h"
#include "ue/game_thread.h"

namespace cvap {

namespace {

// A game thread: runs the queue until stopped, as the tick hook does at every tick.
class Pump {
 public:
  explicit Pump(ue::TaskQueue& queue)
      : thread_([&queue](const std::stop_token& stop) {
          while (!stop.stop_requested()) {
            queue.RunQueued();
            std::this_thread::yield();
          }
        }) {}

 private:
  std::jthread thread_;
};

// A clock the test moves by hand: the work it queues says how long it takes by moving it.
class FakeClock {
 public:
  [[nodiscard]] ue::TaskQueue::Clock Clock() {
    return [this] { return timing::Clock::time_point(now_); };
  }
  void Advance(std::chrono::nanoseconds by) { now_ += by; }

 private:
  std::chrono::nanoseconds now_{1'000'000'000};
};

constexpr auto kMs = std::chrono::milliseconds(1);

// A job of one step that takes `took` on `clock` and records `id` in `ran`.
ue::Job Takes(FakeClock& clock, std::chrono::nanoseconds took, std::vector<int>& ran, int id) {
  return [&clock, took, &ran, id](ue::GameThread) {
    ran.push_back(id);
    clock.Advance(took);
    return ue::Step::kDone;
  };
}

}  // namespace

TEST_CASE("each tick runs queued work in order until its budget is used, and carries the rest") {
  FakeClock clock;
  ue::TaskQueue queue(2 * kMs, clock.Clock());
  std::vector<int> ran;
  for (int id = 0; id < 5; ++id) REQUIRE(queue.Queue("job", Takes(clock, kMs, ran, id)));

  queue.RunQueued();
  CHECK_EQ(ran, std::vector<int>{0, 1});  // 2 ms used: the third waits
  queue.RunQueued();
  CHECK_EQ(ran, std::vector<int>{0, 1, 2, 3});
  queue.RunQueued();
  CHECK_EQ(ran, std::vector<int>{0, 1, 2, 3, 4});
  queue.RunQueued();  // nothing left: not a tick that ran work

  const ue::QueueSummary summary = queue.Take();
  CHECK_EQ(summary.ticks, 3);
  CHECK_EQ(summary.steps, 5);
  CHECK_EQ(summary.most_steps, 2);
  CHECK_EQ(summary.carried, 2);
  CHECK_EQ(summary.worst_tick, 2 * kMs);
  CHECK_EQ(summary.long_steps, 0);
  CHECK_EQ(queue.Peek().steps, 0);  // Take started again
}

TEST_CASE("a step longer than the budget still runs, one per tick, and counts as long") {
  FakeClock clock;
  ue::TaskQueue queue(2 * kMs, clock.Clock());
  std::vector<int> ran;
  REQUIRE(queue.Queue("slow", Takes(clock, 5 * kMs, ran, 0)));
  REQUIRE(queue.Queue("quick", Takes(clock, kMs, ran, 1)));

  queue.RunQueued();
  CHECK_EQ(ran, std::vector<int>{0});
  queue.RunQueued();
  CHECK_EQ(ran, std::vector<int>{0, 1});

  const ue::QueueSummary summary = queue.Peek();
  CHECK_EQ(summary.longest_step, 5 * kMs);
  CHECK_EQ(summary.longest_step_job, "slow");
  CHECK_EQ(summary.long_steps, 1);
  CHECK_EQ(summary.carried, 1);
}

TEST_CASE("a job given as steps goes behind the work queued after it, after each step") {
  FakeClock clock;
  ue::TaskQueue queue(10 * kMs, clock.Clock());
  std::vector<int> ran;
  int steps_left = 3;
  REQUIRE(queue.Queue("steps", [&](ue::GameThread) {
    ran.push_back(10 + steps_left);
    clock.Advance(kMs);
    return --steps_left > 0 ? ue::Step::kMore : ue::Step::kDone;
  }));
  REQUIRE(queue.Queue("one", Takes(clock, kMs, ran, 1)));

  queue.RunQueued();
  CHECK_EQ(ran, std::vector<int>{13, 1, 12, 11});
  CHECK_EQ(queue.Peek().steps, 4);
}

TEST_CASE("a job waits from when it was queued until its first step") {
  FakeClock clock;
  ue::TaskQueue queue(2 * kMs, clock.Clock());
  std::vector<int> ran;
  REQUIRE(queue.Queue("job", Takes(clock, kMs, ran, 0)));
  clock.Advance(7 * kMs);
  queue.RunQueued();
  CHECK_EQ(queue.Peek().longest_wait, 7 * kMs);
}

TEST_CASE("a job queued on the queue's own thread runs later, never at once") {
  FakeClock clock;
  ue::TaskQueue queue(2 * kMs, clock.Clock());
  queue.RunQueued();  // this is the queue's thread now
  std::vector<int> ran;
  REQUIRE(queue.Queue("first", [&](ue::GameThread) {
    ran.push_back(0);
    REQUIRE(queue.Queue("from a step", Takes(clock, kMs, ran, 2)));
    ran.push_back(1);  // Queue returned without running it
    return ue::Step::kDone;
  }));
  CHECK(ran.empty());

  queue.RunQueued();
  CHECK_EQ(ran, std::vector<int>{0, 1, 2});
}

TEST_CASE("closing drops the queued jobs, a job's later steps too, and refuses more") {
  FakeClock clock;
  ue::TaskQueue queue(2 * kMs, clock.Clock());
  std::vector<int> ran;
  REQUIRE(queue.Queue("steps", [&](ue::GameThread) {
    ran.push_back(0);
    clock.Advance(kMs);
    queue.Close();  // a reload while it runs: its next step is dropped
    return ue::Step::kMore;
  }));
  REQUIRE(queue.Queue("waiting", Takes(clock, kMs, ran, 1)));

  queue.RunQueued();
  CHECK_EQ(ran, std::vector<int>{0});
  const Result<void> refused = queue.Queue("refused", Takes(clock, kMs, ran, 2));
  REQUIRE_FALSE(refused);
  CHECK_EQ(refused.error().message, "the mod is stopping");

  queue.Open();
  queue.RunQueued();
  CHECK_EQ(ran, std::vector<int>{0});
}

TEST_CASE("a job that throws is logged and dropped, and the work behind it runs") {
  test::UseFakeHost();
  FakeClock clock;
  ue::TaskQueue queue(2 * kMs, clock.Clock());
  std::vector<int> ran;
  REQUIRE(queue.Queue("broken job",
                      [](ue::GameThread) -> ue::Step { throw std::runtime_error("broken"); }));
  REQUIRE(queue.Queue("next", Takes(clock, kMs, ran, 1)));

  queue.RunQueued();
  queue.RunQueued();
  CHECK_EQ(ran, std::vector<int>{1});
  CHECK_EQ(test::Logged(), std::vector<std::string>{"error: game thread: broken job: broken"});
}

TEST_CASE("work from many threads runs on the queue's thread, each once") {
  ue::TaskQueue queue;
  std::atomic<int> runs{0};
  std::thread::id ran_on;
  int plain_count = 0;  // only the queue's thread touches it: TSan would see a race otherwise

  {
    const Pump pump(queue);
    std::vector<std::jthread> callers;
    callers.reserve(8);
    for (int i = 0; i < 8; ++i) {
      callers.emplace_back([&] {
        for (int j = 0; j < 50; ++j) {
          const Result<void> ran = queue.Run(
              [&](ue::GameThread) {
                ++runs;
                ++plain_count;
                ran_on = std::this_thread::get_id();
              },
              std::chrono::seconds(10));
          CHECK(ran);
        }
      });
    }
  }

  CHECK_EQ(runs, 400);
  CHECK_EQ(plain_count, 400);
  CHECK_NE(ran_on, std::this_thread::get_id());
}

TEST_CASE("work queued with nothing running the queue times out") {
  ue::TaskQueue queue;
  bool ran = false;

  const Result<void> result =
      queue.Run([&](ue::GameThread) { ran = true; }, std::chrono::milliseconds(20));
  REQUIRE_FALSE(result);
  CHECK_EQ(result.error().message, "the game thread didn't run it within 20 ms");

  queue.RunQueued();  // the abandoned work doesn't run later
  CHECK_FALSE(ran);
}

TEST_CASE("on the queue's own thread, work runs at once") {
  ue::TaskQueue queue;
  queue.RunQueued();
  bool ran = false;
  CHECK(queue.Run([&](ue::GameThread) { ran = true; }, std::chrono::milliseconds(0)));
  CHECK(ran);
}

TEST_CASE("closing fails the work waiting and refuses more, until opened") {
  ue::TaskQueue queue;
  std::atomic<bool> returned{false};
  Result<void> waiting;

  {
    const std::jthread caller([&] {
      waiting = queue.Run([](ue::GameThread) {}, std::chrono::seconds(10));
      returned = true;
    });
    // Nothing runs the queue: only closing it ends the wait early (or refuses it, if first).
    while (!returned) {
      queue.Close();
      std::this_thread::yield();
    }
  }

  REQUIRE_FALSE(waiting);
  CHECK_EQ(waiting.error().message, "the mod is stopping");

  bool ran = false;
  {
    const Pump pump(queue);  // something runs the queue now, but closed it takes nothing
    const Result<void> refused =
        queue.Run([&](ue::GameThread) { ran = true; }, std::chrono::seconds(10));
    REQUIRE_FALSE(refused);
    CHECK_EQ(refused.error().message, "the mod is stopping");
    queue.Open();
    CHECK(queue.Run([](ue::GameThread) {}, std::chrono::seconds(10)));
  }
  CHECK_FALSE(ran);
}

TEST_CASE("work that throws fails its caller, and the log says why") {
  test::UseFakeHost();
  ue::TaskQueue queue;
  Result<void> result;

  {
    const Pump pump(queue);
    result = queue.Run([](ue::GameThread) { throw std::runtime_error("broken"); },
                       std::chrono::seconds(10));
  }

  REQUIRE_FALSE(result);
  CHECK_EQ(result.error().message, "the game thread's work failed (see `log`)");
  CHECK_EQ(test::Logged(), std::vector<std::string>{"error: game thread: queued work: broken"});
}

}  // namespace cvap
