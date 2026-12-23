#include "ue/game_thread.hpp"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>
#include <utility>

#include <gml/mod.hpp>

#include "base/entry.hpp"
#include "base/error.hpp"
#include "base/memory.hpp"
#include "ue/ue.hpp"

namespace cvap::ue {

// The one maker of GameThread tokens: for the queued work on the game thread, and for the
// waiter's read-only search of the object array before the first tick (ARCHITECTURE.md,
// "Threads").
class GameThreadAccess {
 public:
  static GameThread token() { return {}; }
};

// Outside an anonymous namespace: shared_ptr<Task> puts Task's name in the DLL, and anonymous
// names depend on the build folder (README, "Releases").
enum class TaskState : std::uint8_t { queued, running, done, failed, abandoned };

struct Task {
  std::function<void(GameThread)> fn;
  TaskState state = TaskState::queued;
};

namespace {

using memory::Address;

std::mutex mutex;  // guards queue and every Task's state
std::condition_variable_any changed;
std::deque<std::shared_ptr<Task>> queue;

std::jthread waiter;
std::atomic<bool> stopping{false};
std::atomic<bool> has_ticked{false};
std::atomic<DWORD> thread_id{0};
std::atomic<std::uint64_t> ticks{0};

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
    const bool ok =
        entry::run("game thread: queued work", [&] { task->fn(GameThreadAccess::token()); });
    {
      const std::scoped_lock lock(mutex);
      task->state = ok ? TaskState::done : TaskState::failed;
    }
    changed.notify_all();
  }
}

// The engine's tick, before the engine's own: the game thread's work.
void on_tick(void* /*self*/, float /*delta_seconds*/, bool /*idle_mode*/) {
  thread_id = GetCurrentThreadId();
  ++ticks;
  if (!has_ticked.exchange(true)) {
    gml::mod::host().info("game thread: first engine tick (thread %lu)", GetCurrentThreadId());
  }
  run_queued();
}

using TickHook = entry::Hook<void (*)(void* self, float delta_seconds, bool idle_mode), &on_tick>;

// The engine object: the first GameEngine (or subclass) that isn't a class default object.
Object find_engine_object(GameThread game_thread) {
  const Class game_engine = find_class(game_thread, "GameEngine");
  if (!game_engine) return {};
  Object engine;
  for_each_object(game_thread, [&](Object object) {
    if (!is_class(object) && !is_default_object(object) && is_a(object, game_engine)) {
      engine = object;
    }
    return !engine;
  });
  return engine;
}

// Read-only passes over the object array from this thread until the engine object exists;
// nothing is called on any object before the first tick.
Result<void> wait_and_hook(const std::stop_token& stop, int tick_slot) {
  const gml::mod::Host& host = gml::mod::host();
  const GameThread search = GameThreadAccess::token();  // the documented exception
  while (!stop.stop_requested()) {
    if (const Object engine = started() ? find_engine_object(search) : Object()) {
      const auto vtable = memory::read<Address>(engine.address());
      const auto slot = memory::read<Address>(vtable + (8 * static_cast<std::size_t>(tick_slot)));
      const Address target = follow_jmps(slot);
      if (const Result<void> hooked = TickHook::install(host, target); !hooked) {
        return fail(std::format("hooking the engine's Tick: {}", hooked.error().message));
      }
      host.info("game thread: hooked %s's Tick (vtable slot 0x%X: %p, body %p)",
                class_name(engine).c_str(), tick_slot, memory::pointer(slot),
                memory::pointer(target));
      return {};
    }
    std::unique_lock lock(mutex);
    changed.wait_for(lock, stop, std::chrono::milliseconds(250), [] { return false; });
  }
  return {};
}

// The errors every caller of run_on_game_thread can get.
Error not_ticked() {
  return {"the engine hasn't ticked yet (it doesn't at the title screen: load a save)"};
}
Error stopping_now() { return {"the mod is stopping"}; }
Error timed_out(std::chrono::milliseconds timeout) {
  return {std::format("the game thread didn't run it within {} s", timeout.count() / 1000)};
}
Error threw() { return {"the game thread's work failed (see `log`)"}; }

}  // namespace

void start_game_thread(const gml::mod::Host& /*host*/, int tick_slot) {
  stopping = false;
  has_ticked = false;
  waiter = std::jthread([tick_slot](const std::stop_token& stop) noexcept {
    entry::run("game thread", [&] { return wait_and_hook(stop, tick_slot); });
  });
}

void stop_game_thread() {
  {
    const std::scoped_lock lock(mutex);
    stopping = true;
  }
  waiter.request_stop();
  if (waiter.joinable()) waiter.join();
  // The hook stays until the host removes it after on_shutdown (TickHook::forget). Until then
  // the detour runs an empty queue.
  TickHook::forget();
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

Result<void> game_thread_ready() {
  if (stopping) return std::unexpected(stopping_now());
  if (TickHook::target() == 0 || !has_ticked) return std::unexpected(not_ticked());
  return {};
}

Result<void> run_on_game_thread(const std::function<void(GameThread)>& fn,
                                std::chrono::milliseconds timeout) {
  if (const Result<void> ready = game_thread_ready(); !ready) return ready;
  if (GetCurrentThreadId() == thread_id) {  // already there: waiting would never end
    if (!entry::run("game thread: work", [&] { fn(GameThreadAccess::token()); })) {
      return std::unexpected(threw());
    }
    return {};
  }
  auto task = std::make_shared<Task>();
  task->fn = fn;
  std::unique_lock lock(mutex);
  queue.push_back(task);
  changed.wait_for(lock, timeout, [&] {
    return task->state != TaskState::queued && task->state != TaskState::running;
  });
  if (task->state == TaskState::queued) task->state = TaskState::abandoned;
  // Once it runs it uses the caller's references: wait for it to finish whatever the timeout.
  changed.wait(lock, [&] { return task->state != TaskState::running; });
  switch (task->state) {
    case TaskState::done:
      return {};
    case TaskState::failed:
      return std::unexpected(threw());
    default:
      return std::unexpected(stopping ? stopping_now() : timed_out(timeout));
  }
}

}  // namespace cvap::ue
