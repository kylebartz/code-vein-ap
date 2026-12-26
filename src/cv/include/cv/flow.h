// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The game's flow: the game instance's UAppFlowManager, whose CurrentFlowState names where the
// game is (FieldAsHost in the world, Title, AvatarCreation, None between two) and whose
// ActiveTransition is the move in progress, named for it
// (ToFieldAsHost_FromTitle_ViaDecidedSavedataToLoad). Read once a tick, it tells a save loaded,
// the return to the title and a new game (research/engine.md, "The progress flags: setters and
// loads").
#ifndef SRC_CV_INCLUDE_CV_FLOW_H_
#define SRC_CV_INCLUDE_CV_FLOW_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "base/error.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// Events (cv/events.h). `via` is the transition's name.
struct SaveLoaded {  // a save was loaded and its world entered (Continue, Load)
  std::string via;
  bool from_title = false;
};
struct SaveUnloaded {  // the game left a save's world for the title screen
  std::string via;
};
struct NewGame {};       // a new game began (character creation opened; the table was just cleared)
struct NewGameSaved {};  // the native first-save gate released the transition to the field

// What the progress flags' copy (cv/flag_copy.h) must do after a change of the flow.
enum class CopyAction : uint8_t {
  kKeep,
  kDrop,     // the table isn't the one being played (the title), or was replaced (a new game)
  kRetake,   // a save's world was entered: take the copy without reporting (it is the save's)
  kCompare,  // back in the world after a transition that wasn't a load: compare and report
};

// A settled state the flow moved to, with what it means.
struct FlowChange {
  std::string state;
  std::string via;  // the last transition on the way, if any
  std::optional<std::variant<SaveLoaded, SaveUnloaded, NewGame, NewGameSaved>> event;
  CopyAction copy = CopyAction::kKeep;
};

// The flow's states, as the game names them, and what they mean (pure: the unit tests drive it).
class FlowWatch {
 public:
  // The flow as read now: the state's name and the transition's (empty: none). A state is settled
  // when it isn't None and no transition is in progress; returns a change when the settled state
  // changes, or when the game settles again in the same state after a transition.
  [[nodiscard]] std::optional<FlowChange> See(std::string_view state, std::string_view transition,
                                              std::string_view event = {});

  // Settled in a save's world (FieldAsHost), where the progress flags are compared.
  [[nodiscard]] bool InField() const { return in_field_; }
  [[nodiscard]] bool AtTitle() const;

 private:
  std::string settled_;  // empty before the first settled state of this load of the DLL
  std::string via_;      // the last transition seen since then
  bool new_game_transition_ = false;
  bool moved_ = false;  // a transition or None seen since then
  bool in_field_ = false;
};

// The flow manager's state now, when it changed since the last call: once a tick from cv's
// every-tick function, which keeps the watch. O(1): two fields and an FName, names read only on
// a change. Empty while the declarations aren't resolved or there is no game instance.
[[nodiscard]] std::optional<FlowChange> WatchFlow(ue::GameThread game_thread);

// Whether the last WatchFlow saw the game settled in a save's world.
[[nodiscard]] bool InField(ue::GameThread game_thread);

// Whether the last WatchFlow saw a settled title screen.
[[nodiscard]] bool AtTitle(ue::GameThread game_thread);

// Reads the live flow without advancing the journal, including within a single queued operation.
[[nodiscard]] Result<bool> InFieldNow(ue::GameThread game_thread);

// Queries the current network mode, including during character creation.
[[nodiscard]] Result<bool> IsOffline(ue::GameThread game_thread);

// Requires a settled host field and the game's Offline mode.
[[nodiscard]] Result<void> RequireOfflineField(ue::GameThread game_thread);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_FLOW_H_
