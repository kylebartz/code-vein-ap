// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Development-only, opt-in observations of private UButtons. The original handlers run normally.
#ifndef SRC_CV_INCLUDE_CV_BUTTON_EVENTS_H_
#define SRC_CV_INCLUDE_CV_BUTTON_EVENTS_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"
#include "ue/game_thread.h"

namespace cvap::cv {

enum class ButtonEdge : uint8_t { kPressed, kReleased, kClicked };

struct ButtonWatch {
  memory::Address address = 0;
  uint64_t control = 0;
};
struct ButtonEvent {
  uint64_t control = 0;
  ButtonEdge edge = ButtonEdge::kPressed;
};
struct ButtonBatch {
  uint64_t owner = 0;
  uint64_t id = 0;
  bool overflow = false;
  std::array<ButtonEvent, 16> events{};
  std::size_t count = 0;
};

// Off the game thread with build::FindButtonHandlers' verified targets. A partial installation
// stays inert. The host removes all hooks after StopButtonEvents at shutdown.
[[nodiscard]] Result<void> PrepareButtonEvents(const gml::mod::Host& host, memory::Address pressed,
                                               memory::Address released, memory::Address clicked);
[[nodiscard]] bool ButtonEventsReady();
void StopButtonEvents();

// Replaces any previous watch, dropping its events. Supply a new nonzero owner per mount and
// 1..8 buttons with distinct nonzero addresses and control IDs. Forget before detaching them.
[[nodiscard]] Result<void> WatchButtons(ue::GameThread thread, uint64_t owner,
                                        std::span<const ButtonWatch> controls);
void ForgetButtons(ue::GameThread thread);

// Each drain gets a fresh id while watching. Overflow discards the entire batch and requires
// cancelling any pending press. Revalidate the mount and control ownership before acting.
[[nodiscard]] ButtonBatch DrainButtons(ue::GameThread thread);
[[nodiscard]] Result<void> CallButtonObserversIdle(ue::GameThread thread, int calls);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_BUTTON_EVENTS_H_
