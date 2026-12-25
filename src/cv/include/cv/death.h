// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The player's death, observed: a hook on AIDataManager::OnPlayerDeath's implementation, which the
// game's death sequence calls once per death of the player character, as the death fade begins,
// and not for an enemy's (research/engine.md, "Detecting the player's death"). Each death is a
// PlayerDied event (cv/events.h). Development builds can also request the player's death.
#ifndef SRC_CV_INCLUDE_CV_DEATH_H_
#define SRC_CV_INCLUDE_CV_DEATH_H_

#include <array>
#include <cstdint>
#include <string_view>

#include "base/error.h"
#include "base/memory.h"
#include "ue/declare.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// How a character falls when it is downed or dies: the game's ECharacterDownType, the DownType
// that CharacterHelper:TryExecuteDeath takes (#8's kill passes kNone). Values as the game has them
// (research/engine.md, "Enums").
enum class CharacterDownType : uint8_t {
  kNone = 0,
  kProne = 1,
  kSupine = 2,
  kStun = 3,
  kCustom = 4,
};

}  // namespace cvap::cv

template <>
struct cvap::ue::GameEnum<cvap::cv::CharacterDownType> {
  using E = cvap::cv::CharacterDownType;
  static constexpr std::string_view kName = "ECharacterDownType";
  static constexpr std::array<EnumValueName<E>, 5> kValues = {{{E::kNone, "None"},
                                                               {E::kProne, "Prone"},
                                                               {E::kSupine, "Supine"},
                                                               {E::kStun, "Stun"},
                                                               {E::kCustom, "Custom"}}};
};

namespace cvap::cv {

// What the death hook has seen since this load of the DLL hooked it at the first tick: where it
// is (0 if it isn't hooked) and how many deaths.
struct DeathsSeen {
  memory::Address implementation = 0;
  int deaths = 0;
};
[[nodiscard]] DeathsSeen SeenDeaths();

#ifdef CVAP_DEV
// Forces the current player character's normal death sequence in an offline field.
[[nodiscard]] Result<void> KillPlayer(ue::GameThread game_thread);
#endif

// For the performance suite: calls AIDataManager:OnPlayerDeath through ProcessEvent `calls` times
// with no world and no target, which the game's implementation has nothing to act on and the hook
// doesn't record, so the hook's observer is timed without a death. Fails if the module's
// declarations didn't resolve.
[[nodiscard]] Result<void> CallDeathHookIdle(ue::GameThread game_thread, int calls);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_DEATH_H_
