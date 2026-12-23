#include "ue/game_thread.hpp"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <mutex>
#include <stop_token>
#include <thread>
#include <utility>

#include <gml/mod.hpp>

#include "base/entry.hpp"
#include "base/error.hpp"
#include "base/memory.hpp"
#include "game_thread_access.hpp"
#include "ue/task_queue.hpp"
#include "ue/ue.hpp"

namespace cvap::ue {

namespace {

using memory::Address;

TaskQueue queue;
std::mutex waiter_mutex;  // for the waiter's sleep between searches
std::condition_variable_any waiter_wake;
std::jthread waiter;
std::atomic<bool> has_ticked{false};
std::atomic<DWORD> thread_id{0};
std::atomic<std::uint64_t> ticks{0};

// The engine's tick, before the engine's own: the game thread's work.
void on_tick(void* /*self*/, float /*delta_seconds*/, bool /*idle_mode*/) {
  thread_id = GetCurrentThreadId();
  ++ticks;
  if (!has_ticked.exchange(true)) {
    gml::mod::host().info("game thread: first engine tick (thread %lu)", GetCurrentThreadId());
  }
  queue.run_queued();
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

    std::unique_lock lock(waiter_mutex);
    waiter_wake.wait_for(lock, stop, std::chrono::milliseconds(250), [] { return false; });
  }
  return {};
}

Error not_ticked() {
  return {"the engine hasn't ticked yet (it doesn't at the title screen: load a save)"};
}

}  // namespace

void start_game_thread(const gml::mod::Host& /*host*/, int tick_slot) {
  has_ticked = false;
  queue.open();
  waiter = std::jthread([tick_slot](const std::stop_token& stop) noexcept {
    entry::run("game thread", [&] { return wait_and_hook(stop, tick_slot); });
  });
}

void stop_game_thread() {
  queue.close();
  waiter.request_stop();
  if (waiter.joinable()) waiter.join();
  // The hook stays until the host removes it after on_shutdown (TickHook::forget). Until then
  // the detour runs a closed queue.
  TickHook::forget();
}

bool ticked() { return has_ticked; }
std::uint64_t tick_count() { return ticks; }
unsigned long game_thread_id() { return thread_id; }

Result<void> game_thread_ready() {
  if (TickHook::target() == 0 || !has_ticked) return std::unexpected(not_ticked());
  return {};
}

Result<void> run_on_game_thread(const std::function<void(GameThread)>& fn,
                                std::chrono::milliseconds timeout) {
  if (const Result<void> ready = game_thread_ready(); !ready) return ready;
  return queue.run(fn, timeout);
}

}  // namespace cvap::ue
