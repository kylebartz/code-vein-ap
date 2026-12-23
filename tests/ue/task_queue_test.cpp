#include "ue/task_queue.hpp"

#include <atomic>
#include <chrono>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

#include <doctest/doctest.h>

#include "base/error.hpp"
#include "support/fake_host.hpp"
#include "ue/game_thread.hpp"

namespace cvap {

namespace {

using namespace std::chrono_literals;

// A game thread: runs the queue until stopped, as the tick hook does at every tick.
class Pump {
 public:
  explicit Pump(ue::TaskQueue& queue)
      : thread_([&queue](const std::stop_token& stop) {
          while (!stop.stop_requested()) {
            queue.run_queued();
            std::this_thread::yield();
          }
        }) {}

 private:
  std::jthread thread_;
};

}  // namespace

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
          const Result<void> ran = queue.run(
              [&](ue::GameThread) {
                ++runs;
                ++plain_count;
                ran_on = std::this_thread::get_id();
              },
              10s);
          CHECK(ran);
        }
      });
    }
  }

  CHECK(runs == 400);
  CHECK(plain_count == 400);
  CHECK(ran_on != std::this_thread::get_id());
}

TEST_CASE("work queued with nothing running the queue times out") {
  ue::TaskQueue queue;
  bool ran = false;

  const Result<void> result = queue.run([&](ue::GameThread) { ran = true; }, 20ms);
  REQUIRE_FALSE(result);
  CHECK(result.error().message == "the game thread didn't run it within 20 ms");

  queue.run_queued();  // the abandoned work doesn't run later
  CHECK_FALSE(ran);
}

TEST_CASE("on the queue's own thread, work runs at once") {
  ue::TaskQueue queue;
  queue.run_queued();
  bool ran = false;
  CHECK(queue.run([&](ue::GameThread) { ran = true; }, 0ms));
  CHECK(ran);
}

TEST_CASE("closing fails the work waiting and refuses more, until opened") {
  ue::TaskQueue queue;
  std::atomic<bool> returned{false};
  Result<void> waiting;

  {
    const std::jthread caller([&] {
      waiting = queue.run([](ue::GameThread) {}, 10s);
      returned = true;
    });
    // Nothing runs the queue: only closing it ends the wait early (or refuses it, if first).
    while (!returned) {
      queue.close();
      std::this_thread::yield();
    }
  }

  REQUIRE_FALSE(waiting);
  CHECK(waiting.error().message == "the mod is stopping");

  bool ran = false;
  {
    const Pump pump(queue);  // something runs the queue now, but closed it takes nothing
    const Result<void> refused = queue.run([&](ue::GameThread) { ran = true; }, 10s);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().message == "the mod is stopping");
    queue.open();
    CHECK(queue.run([](ue::GameThread) {}, 10s));
  }
  CHECK_FALSE(ran);
}

TEST_CASE("work that throws fails its caller, and the log says why") {
  test::use_fake_host();
  ue::TaskQueue queue;
  Result<void> result;

  {
    const Pump pump(queue);
    result = queue.run([](ue::GameThread) { throw std::runtime_error("broken"); }, 10s);
  }

  REQUIRE_FALSE(result);
  CHECK(result.error().message == "the game thread's work failed (see `log`)");
  CHECK(test::logged() == std::vector<std::string>{"error: game thread: queued work: broken"});
}

}  // namespace cvap
