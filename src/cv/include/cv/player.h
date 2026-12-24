// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The player character as a typed handle: BP_Player_C (BP_Player_Tutorial_C in the prologue),
// whose native class is the studio's AHumanCommonBase (the SDK's chain: BP_Player_C,
// BP_HumanCommonBase_C, AHumanCommonBase, ..., AAppCharacter, ACharacter).
#ifndef SRC_CV_INCLUDE_CV_PLAYER_H_
#define SRC_CV_INCLUDE_CV_PLAYER_H_

#include "base/error.h"
#include "base/memory.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

class Player {
 public:
  // The player character, from the game instance through GameplayStatics:GetPlayerCharacter; an
  // empty handle when there is none (no save loaded, or between levels). Fails if the module's
  // declarations didn't resolve, or the character isn't a HumanCommonBase.
  [[nodiscard]] static Result<Player> Find(ue::GameThread game_thread);

  constexpr Player() = default;
  constexpr explicit operator bool() const { return static_cast<bool>(character_); }
  [[nodiscard]] constexpr ue::Object Character() const { return character_; }

  // CharacterHelper:IsDying on it, called through ProcessEvent.
  [[nodiscard]] bool Dying(ue::GameThread game_thread) const;

 private:
  constexpr explicit Player(ue::Object character) : character_(character) {}

  ue::Object character_;
};

// What the hook on CharacterHelper::IsDying's implementation has seen since this load of the DLL
// hooked it at the first tick: where it is (0 if it isn't hooked), how many calls, and the last
// call's target if it still exists (empty if the engine has destroyed it since, or none was seen).
struct IsDyingCalls {
  memory::Address implementation = 0;
  int count = 0;
  ue::Object last_target;
};
[[nodiscard]] IsDyingCalls SeenIsDyingCalls(ue::GameThread game_thread);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_PLAYER_H_
