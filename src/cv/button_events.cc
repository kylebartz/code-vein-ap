// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/button_events.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <span>
#include <utility>

#include "gml/mod.h"

#include "base/entry.h"
#include "base/error.h"
#include "base/memory.h"
#include "base/timing.h"
#include "ue/game_thread.h"

namespace cvap::cv {
namespace {

// Only installation and shutdown take the lock. The detours can outlive shutdown, so retire
// their generation without touching the game thread's watch or the host's trampolines.
std::mutex lifecycle;
uint64_t last_generation = 0;
std::atomic<uint64_t> active = 0;

struct Watch {
  uint64_t generation = 0;
  std::array<ButtonWatch, 8> controls{};
  ButtonBatch pending;
};
Watch watch;
uint64_t last_batch = 0;

bool Watching() { return watch.generation != 0 && watch.generation == active.load(); }

void Record(void* self, ButtonEdge edge) {
  if (!ue::IsGameThread() || !Watching() || self == nullptr) return;
  auto& pending = watch.pending;
  if (pending.overflow) return;
  const auto found =
      std::ranges::find(watch.controls, memory::AddressOf(self), &ButtonWatch::address);
  if (found == watch.controls.end()) return;
  if (pending.count == pending.events.size()) {
    pending.overflow = true;
    pending.count = 0;
    return;
  }
  pending.events.at(pending.count++) = {.control = found->control, .edge = edge};
}

timing::Timing pressed_time{std::chrono::microseconds(10)};
timing::Timing released_time{std::chrono::microseconds(10)};
timing::Timing clicked_time{std::chrono::microseconds(10)};

void Pressed(void* self) {
  const timing::Scope sample(pressed_time);
  Record(self, ButtonEdge::kPressed);
}
void Released(void* self) {
  const timing::Scope sample(released_time);
  Record(self, ButtonEdge::kReleased);
}
void Clicked(void* self, void* /*reply*/) {
  const timing::Scope sample(clicked_time);
  Record(self, ButtonEdge::kClicked);
}

// Steam Win64 (research/connection-ui.md, "Native source for the adapter"). All take this in
// RCX. Clicked also takes the caller's FReply storage in RDX and returns it in RAX. The original
// alone constructs the reply. entry::Hook forwards both arguments and the result unchanged.
using PressHook = entry::Hook<decltype(&Pressed), &Pressed>;
using ReleaseHook = entry::Hook<decltype(&Released), &Released>;
using ClickHook = entry::Hook<void* (*)(void*, void*), &Clicked>;

}  // namespace

bool ButtonEventsReady() { return active.load() != 0; }

Result<void> PrepareButtonEvents(const gml::mod::Host& host, memory::Address pressed,
                                 memory::Address released, memory::Address clicked) {
  const std::scoped_lock lock(lifecycle);
  if (pressed == 0 || released == 0 || clicked == 0 || pressed == released || pressed == clicked ||
      released == clicked) {
    return Fail("invalid UButton handlers");
  }
  if (PressHook::Target() != 0) {
    if (ButtonEventsReady() && PressHook::Target() == pressed &&
        ReleaseHook::Target() == released && ClickHook::Target() == clicked) {
      return {};
    }
    return Fail("UButton hooks already installed or incomplete");
  }
  const auto press = PressHook::Install(host, pressed);
  if (!press) return press;
  const auto release = ReleaseHook::Install(host, released);
  if (!release) return release;
  const auto click = ClickHook::Install(host, clicked);
  if (!click) return click;
  timing::Register("hook UButton:SlateHandlePressed", &pressed_time);
  timing::Register("hook UButton:SlateHandleReleased", &released_time);
  timing::Register("hook UButton:SlateHandleClicked", &clicked_time);
  active.store(++last_generation);
  return {};
}

void StopButtonEvents() {
  const std::scoped_lock lock(lifecycle);
  active.store(0);
  PressHook::Forget();
  ReleaseHook::Forget();
  ClickHook::Forget();
}

void ForgetButtons(ue::GameThread thread) {
  thread.Check();
  watch = {};
}

Result<void> WatchButtons(ue::GameThread thread, uint64_t owner,
                          std::span<const ButtonWatch> controls) {
  ForgetButtons(thread);
  const auto generation = active.load();
  if (generation == 0) return Fail("UButton observers unavailable");
  Watch next;
  if (owner == 0 || controls.empty() || controls.size() > next.controls.size()) {
    return Fail("invalid button watch");
  }
  std::size_t index = 0;
  for (const auto& control : controls) {
    if (control.address == 0 || control.control == 0 ||
        std::ranges::any_of(next.controls, [&](const ButtonWatch& prior) {
          return prior.address == control.address || prior.control == control.control;
        })) {
      return Fail("missing or duplicate button");
    }
    next.controls.at(index++) = control;
  }
  next.generation = generation;
  next.pending.owner = owner;
  watch = next;
  return {};
}

ButtonBatch DrainButtons(ue::GameThread thread) {
  thread.Check();
  if (!Watching()) return {};
  watch.pending.id = ++last_batch;
  return std::exchange(watch.pending, ButtonBatch{.owner = watch.pending.owner});
}

Result<void> CallButtonObserversIdle(ue::GameThread thread, int calls) {
  thread.Check();
  if (!ButtonEventsReady()) return {};
  const auto presses = pressed_time.Peek().count;
  const auto releases = released_time.Peek().count;
  const auto clicks = clicked_time.Peek().count;
  for (int i = 0; i < calls; ++i) {
    Pressed(nullptr);
    Released(nullptr);
    Clicked(nullptr, nullptr);
  }
  if (std::cmp_less(pressed_time.Peek().count - presses, calls) ||
      std::cmp_less(released_time.Peek().count - releases, calls) ||
      std::cmp_less(clicked_time.Peek().count - clicks, calls)) {
    return Fail("idle calls did not reach the UButton observers");
  }
  return {};
}

}  // namespace cvap::cv
