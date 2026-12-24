// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// What the game layer saw the game do, as events (docs/scope.md, "The client mod": cv -> ap).
// cv/'s modules emit them on the game thread, from a job their hook queued, never from the hook's
// observer (docs/standards/performance.md); the subscribers are dev/'s journal and, later, ap/.
//
// An event is plain data copied out of the game, with no handles, so a subscriber may keep it.
#ifndef SRC_CV_INCLUDE_CV_EVENTS_H_
#define SRC_CV_INCLUDE_CV_EVENTS_H_

#include <cstdint>
#include <string>
#include <variant>

#include "ue/game_thread.h"

namespace cvap::cv {

// The player character died: the game's death sequence decided it, as the death fade began
// (AIDataManager:OnPlayerDeath; research/engine.md, "Detecting the player's death"). Once per
// death.
struct PlayerDied {
  std::string character;  // the dying character's object name, e.g. BP_Player_C_0
  std::string level;      // the world its level belongs to, e.g. MainGame
};

// Each kind of event; a module adds its own here.
using EventData = std::variant<PlayerDied>;

struct Event {
  uint64_t tick = 0;  // ue::TickCount() when the hook saw it happen, not when it was delivered
  EventData data;
};

// A subscriber is called on the game thread for each event, in the order they were emitted.
using Subscriber = void (*)(ue::GameThread game_thread, const Event& event);

// From OnInit and OnShutdown (any thread): subscribing twice is once; unsubscribing one that isn't
// subscribed does nothing.
void Subscribe(Subscriber subscriber);
void Unsubscribe(Subscriber subscriber);

// For cv/'s modules: gives `event` to each subscriber, in the order they subscribed.
void Emit(ue::GameThread game_thread, const Event& event);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_EVENTS_H_
