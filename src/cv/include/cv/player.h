// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The player character as a typed handle: BP_Player_C (BP_Player_Tutorial_C in the prologue),
// whose native class is the studio's AHumanCommonBase (the SDK's chain: BP_Player_C,
// BP_HumanCommonBase_C, AHumanCommonBase, ..., AAppCharacter, ACharacter).
#ifndef SRC_CV_INCLUDE_CV_PLAYER_H_
#define SRC_CV_INCLUDE_CV_PLAYER_H_

#include "base/error.h"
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
  // True for the prologue's character (BP_Player_Tutorial_C), whose inventory the game doesn't
  // save: an item given to it was gone after a native save and Continue (research/granting.md).
  [[nodiscard]] bool InPrologue() const;

 private:
  constexpr explicit Player(ue::Object character) : character_(character) {}

  ue::Object character_;
};

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_PLAYER_H_
