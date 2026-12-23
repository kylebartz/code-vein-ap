#include "ue/game_thread.hpp"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#include <gml/mod.hpp>

#include "ue/ue.hpp"

namespace cvap::ue {

// Outside the anonymous namespace: shared_ptr<Task> puts Task's name in the DLL, and anonymous
// names depend on the build folder (README, "Releases").
enum class TaskState : std::uint8_t { queued, running, done, abandoned };

struct Task {
  std::function<void()> fn;
  TaskState state = TaskState::queued;
};

namespace {

using TickFn = void (*)(void* self, float delta_seconds, bool idle_mode);

std::mutex mutex;  // guards queue and every Task's state
std::condition_variable changed;
std::deque<std::shared_ptr<Task>> queue;

std::jthread waiter;
std::atomic<bool> stopping{false};
std::atomic<bool> has_ticked{false};
std::atomic<std::uintptr_t> hooked_target{0};
std::atomic<DWORD> thread_id{0};
std::atomic<std::uint64_t> ticks{0};
TickFn original_tick;

void run_queued() {
  for (;;) {
    std::shared_ptr<Task> task;
    {
      const std::scoped_lock lock(mutex);
      if (queue.empty()) return;
      task = std::move(queue.front());
      queue.pop_front();
      if (task->state != TaskState::queued) continue;  // abandoned by a caller that gave up
      task->state = TaskState::running;
    }
    task->fn();
    {
      const std::scoped_lock lock(mutex);
      task->state = TaskState::done;
    }
    changed.notify_all();
  }
}

void tick_detour(void* self, float delta_seconds, bool idle_mode) {
  thread_id = GetCurrentThreadId();
  ++ticks;
  if (!has_ticked.exchange(true)) {
    gml::mod::host().info("game thread: first engine tick (thread %lu)", GetCurrentThreadId());
  }
  run_queued();
  original_tick(self, delta_seconds, idle_mode);
}

// The engine object: the first GameEngine (or subclass) that isn't a class default object.
Object find_engine_object() {
  const Object game_engine = find_class("GameEngine");
  if (!game_engine) return 0;
  Object engine = 0;
  for_each_object([&](Object object) {
    if (!is_class(object) && !is_default_object(object) && is_a(object, game_engine)) {
      engine = object;
    }
    return !engine;
  });
  return engine;
}

void wait_and_hook(int tick_slot) {
  const gml::mod::Host& host = gml::mod::host();
  // Read-only passes over the object array from this thread until the engine object exists;
  // nothing is called on any object before the first tick.
  while (!stopping) {
    if (started()) {
      if (const Object engine = find_engine_object()) {
        const auto vtable = *reinterpret_cast<const std::uintptr_t*>(engine);
        const auto slot = *reinterpret_cast<const std::uintptr_t*>(
            vtable + (8 * static_cast<std::size_t>(tick_slot)));
        const std::uintptr_t target = follow_jmps(slot);
        if (host.hook(reinterpret_cast<void*>(target), &tick_detour, &original_tick)) {
          hooked_target = target;
          host.info("game thread: hooked %s's Tick (vtable slot 0x%X: %p, body %p)",
                    class_name(engine).c_str(), tick_slot, reinterpret_cast<void*>(slot),
                    reinterpret_cast<void*>(target));
        } else {
          host.error("game thread: hooking the engine's Tick at %p failed",
                     reinterpret_cast<void*>(target));
        }
        return;
      }
    }
    std::unique_lock lock(mutex);
    changed.wait_for(lock, std::chrono::milliseconds(250), [] { return stopping.load(); });
  }
}

}  // namespace

void start_game_thread(const gml::mod::Host& /*host*/, int tick_slot) {
  stopping = false;
  has_ticked = false;
  waiter = std::jthread(wait_and_hook, tick_slot);
}

void stop_game_thread() {
  {
    const std::scoped_lock lock(mutex);
    stopping = true;
  }
  changed.notify_all();
  if (waiter.joinable()) waiter.join();
  // The hook stays until the host removes it after on_shutdown: the host waits for calls inside
  // it to leave before freeing the trampoline, which unhooking from here would not. Until then
  // the detour runs an empty queue.
  hooked_target = 0;
  {
    const std::scoped_lock lock(mutex);
    for (auto& task : queue) {
      if (task->state == TaskState::queued) task->state = TaskState::abandoned;
    }
    queue.clear();
  }
  changed.notify_all();
}

bool ticked() { return has_ticked; }
std::uint64_t tick_count() { return ticks; }
unsigned long game_thread_id() { return thread_id; }

bool run_on_game_thread(const std::function<void()>& fn, unsigned timeout_ms) {
  if (!hooked_target || stopping) return false;
  if (GetCurrentThreadId() == thread_id) {  // already there: waiting would never end
    fn();
    return true;
  }
  auto task = std::make_shared<Task>();
  task->fn = fn;
  std::unique_lock lock(mutex);
  queue.push_back(task);
  changed.wait_for(lock, std::chrono::milliseconds(timeout_ms), [&] {
    return task->state == TaskState::done || task->state == TaskState::abandoned;
  });
  if (task->state == TaskState::queued) task->state = TaskState::abandoned;
  // Once it runs it uses the caller's references: wait for it to finish whatever the timeout.
  changed.wait(lock, [&] { return task->state != TaskState::running; });
  return task->state == TaskState::done;
}

}  // namespace cvap::ue
