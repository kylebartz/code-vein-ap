// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/game_thread.h"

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
#include <optional>
#include <stop_token>
#include <string_view>
#include <thread>
#include <utility>

#include "gml/mod.h"

#include "base/entry.h"
#include "base/error.h"
#include "base/memory.h"
#include "base/timing.h"
#include "ue/game_thread_access.h"
#include "ue/task_queue.h"
#include "ue/ue.h"

namespace cvap::ue {

namespace {

using memory::Address;

// The objects with destructors. Google's guide allows no global that has one, so they are made on
// first use and never destroyed (one set per load of the DLL): Start and Stop open and close the
// queue and start and join the waiter, which is all a reload needs.
struct GameThreadObjects {
  TaskQueue queue;
  std::mutex waiter_mutex;  // for the waiter's sleep between searches
  std::condition_variable_any waiter_wake;
  std::jthread waiter;
};

GameThreadObjects& Objects() {
  static auto& objects = *new GameThreadObjects;
  return objects;
}

std::atomic<bool> has_ticked{false};
std::atomic<FirstTick> first_tick_function{nullptr};
std::atomic<EveryTick> every_tick_function{nullptr};
// StopGameThread waits for the tick callbacks and any queue step already running. OnShutdown
// can then tear down the state they use before the host removes the hooks.
std::atomic<int> ticks_running{0};

class RunningTick {
 public:
  RunningTick() { ++ticks_running; }
  RunningTick(const RunningTick&) = delete;
  RunningTick& operator=(const RunningTick&) = delete;
  RunningTick(RunningTick&&) = delete;
  RunningTick& operator=(RunningTick&&) = delete;
  ~RunningTick() {
    --ticks_running;
    ticks_running.notify_all();
  }
};

std::atomic<DWORD> thread_id{0};
std::atomic<uint64_t> ticks{0};
// The object whose Tick is hooked, and its slot: ue::Engine gives it while the slot still holds it.
std::atomic<Address> engine_object{0};
std::atomic<int> engine_index{-1};

// The time between two ticks (a frame; over 50 ms, a hitch the player sees) and the mod's work in
// each tick, for `perf`; and how long this load's first tick took (resolving the declarations,
// installing the hooks), kept apart so that `perf` doesn't reset it. -1 before it has run.
timing::Timing frame_time{std::chrono::milliseconds(50)};
timing::Timing tick_work_time{std::chrono::milliseconds(2)};
std::atomic<int64_t> first_tick_nanoseconds{-1};
std::atomic<int64_t> last_tick{0};  // timing::Clock's count at the last tick, 0 before the first

// The engine's tick, before the engine's own: the game thread's work.
void OnTick(void* /*self*/, float /*delta_seconds*/, bool /*idle_mode*/) {
  const timing::Clock::time_point now = timing::Clock::now();
  if (const int64_t last = last_tick.exchange(now.time_since_epoch().count()); last != 0) {
    frame_time.Add(now - timing::Clock::time_point(timing::Clock::duration(last)));
  }
  const timing::Scope work(tick_work_time);

  thread_id = GetCurrentThreadId();
  ++ticks;
  const RunningTick running;  // before reading the functions, which StopGameThread clears first
  if (!has_ticked.exchange(true)) {
    gml::mod::CurrentHost().Info("game thread: first engine tick (thread {})",
                                 GetCurrentThreadId());
    if (const FirstTick first_tick = first_tick_function) {
      entry::Run("first tick", [&] { return first_tick(GameThreadAccess::Token()); });
    }
    first_tick_nanoseconds = (timing::Clock::now() - now).count();
  }
  if (const EveryTick every_tick = every_tick_function) {
    entry::Run("every tick", [&] { every_tick(GameThreadAccess::Token()); });
  }
  Objects().queue.RunQueued();
}

using TickHook = entry::Hook<void (*)(void* self, float delta_seconds, bool idle_mode), &OnTick>;

// Read-only passes over the object array from this thread until the engine object exists;
// nothing is called on any object before the first tick.
Result<void> WaitAndHook(const std::stop_token& stop, int tick_slot) {
  const gml::mod::Host& host = gml::mod::CurrentHost();
  const GameThread search = GameThreadAccess::Token();  // the documented exception

  while (!stop.stop_requested()) {
    if (const Object engine = Started() ? FindEngineObject(search) : Object()) {
      const auto vtable = memory::Read<Address>(engine.Address());
      const auto slot = memory::Read<Address>(vtable + (8 * static_cast<std::size_t>(tick_slot)));
      const Address target = FollowJmps(slot);

      // Kept before the hook goes in: the first tick may come before Install returns.
      engine_object = engine.Address();
      engine_index = ObjectIndex(engine);
      if (const Result<void> hooked = TickHook::Install(host, target); !hooked) {
        engine_object = 0;
        engine_index = -1;
        return Fail(std::format("hooking the engine's Tick: {}", hooked.error().message));
      }

      host.Info("game thread: hooked {}'s Tick (vtable slot 0x{:X}: {:016X}, body {:016X})",
                ClassName(engine), tick_slot, slot, target);
      return {};
    }

    std::unique_lock lock(Objects().waiter_mutex);
    Objects().waiter_wake.wait_for(lock, stop, std::chrono::milliseconds(250),
                                   [] { return false; });
  }
  return {};
}

Error NotTicked() {
  return {"the engine hasn't ticked yet (it doesn't at the title screen: load a save)"};
}

}  // namespace

void StartGameThread(const gml::mod::Host& /*host*/, int tick_slot, FirstTick first_tick,
                     EveryTick every_tick) {
  timing::Register("frame", &frame_time);
  timing::Register("tick work", &tick_work_time);
  has_ticked = false;
  first_tick_function = first_tick;
  every_tick_function = every_tick;
  Objects().queue.Open();
  Objects().waiter = std::jthread([tick_slot](const std::stop_token& stop) noexcept {
    entry::Run("game thread", [&] { return WaitAndHook(stop, tick_slot); });
  });
}

void StopGameThread() {
  first_tick_function = nullptr;
  every_tick_function = nullptr;
  Objects().queue.Close();
  for (int running = ticks_running; running != 0; running = ticks_running) {
    ticks_running.wait(running);
  }
  Objects().waiter.request_stop();
  if (Objects().waiter.joinable()) Objects().waiter.join();
  // The hook stays until the host removes it after OnShutdown (TickHook::Forget). Until then
  // the detour runs a closed queue.
  TickHook::Forget();
}

Object Engine(GameThread game_thread) {
  game_thread.Check();
  return StillAt(game_thread, engine_index, Object(engine_object));
}

std::optional<std::chrono::nanoseconds> FirstTickDuration() {
  const int64_t nanoseconds = first_tick_nanoseconds;
  if (nanoseconds < 0) return std::nullopt;
  return std::chrono::nanoseconds(nanoseconds);
}

bool Ticked() { return has_ticked; }
uint64_t TickCount() { return ticks; }
uint32_t GameThreadId() { return thread_id; }
bool IsGameThread() { return GetCurrentThreadId() == GameThreadId(); }

std::optional<GameThread> GameThread::Current() {
  if (!IsGameThread()) return std::nullopt;
  return GameThreadAccess::Token();
}

Result<void> GameThreadReady() {
  if (TickHook::Target() == 0 || !has_ticked) return std::unexpected(NotTicked());
  return {};
}

Result<void> RunOnGameThread(const std::function<void(GameThread)>& fn,
                             std::chrono::milliseconds timeout) {
  if (const Result<void> ready = GameThreadReady(); !ready) return ready;
  return Objects().queue.Run(fn, timeout);
}

Result<void> QueueOnGameThread(std::string_view name, Job job) {
  if (const Result<void> ready = GameThreadReady(); !ready) return ready;
  return Objects().queue.Queue(name, std::move(job));
}

QueueSummary PeekQueueSummary() { return Objects().queue.Peek(); }
QueueSummary TakeQueueSummary() { return Objects().queue.Take(); }

}  // namespace cvap::ue
