// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// What the game layer saw the game do, as events (docs/scope.md, "The client mod": cv -> ap).
// cv/'s modules emit them on the game thread, from a queued job or from cv's every-tick function
// (the flow's events), never from a hook's observer (docs/standards/performance.md); the
// subscribers are dev/'s journal and, later, ap/.
//
// An event is plain data copied out of the game, with no handles, so a subscriber may keep it.
#ifndef SRC_CV_INCLUDE_CV_EVENTS_H_
#define SRC_CV_INCLUDE_CV_EVENTS_H_

#include <cstdint>
#include <string>
#include <variant>

#include "cv/flag_copy.h"
#include "cv/flow.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// The player character died: the game's death sequence decided it, as the death fade began
// (AIDataManager:OnPlayerDeath; research/engine.md, "Detecting the player's death"). Once per
// death.
struct PlayerDied {
  std::string character;  // the dying character's object name, e.g. BP_Player_C_0
  std::string level;      // the world its level belongs to, e.g. MainGame
};

// An item was given to a character: ItemComponent:RPCServer_GainItem, which a ground item's pickup
// calls (research/engine.md, "Hooking a member function"). Once per call that gives an article
// (a call with none, as the performance suite's, emits nothing); #7 ties it to the pickup.
struct ItemGained {
  std::string article;  // the article's object name, e.g. DA_Item_Expendables_NonEssential_9
  int32_t count = 0;
  std::string owner;  // the character whose item component it went to, e.g. BP_Player_C_0
};

// Each kind of event; a module adds its own here.
// The flag journal's (cv/flag_copy.h, cv/flow.h): a flag that changed, the writes that changed
// nothing, and the loads that replace the table.
using EventData = std::variant<PlayerDied, ItemGained, FlagSet, FlagWritesUnchanged, SaveLoaded,
                               SaveUnloaded, NewGame>;

struct Event {
  // ue::TickCount() when it was observed (the hook's call, the flow read, or the pass that found
  // it), not when it was delivered.
  uint64_t tick = 0;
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
