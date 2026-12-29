// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_BOSSES_H_
#define SRC_CV_INCLUDE_CV_BOSSES_H_

#include <cstdint>
#include <optional>
#include <string_view>

#include "base/error.h"
#include "base/memory.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// The one boss reward the AP layer replaces: the arena whose BossDefeatSymbol is `defeat_symbol`,
// in its final phase, with exactly one host reward row of `article` (the article's object name)
// x `count`. Its award to the local player inside that arena's reward call is withheld once, at
// the award guard on CharacterHelper:GetItemOrWeaponOrJinkaku; the call, its co-op and guest
// lists, Haze and the defeat stay the game's (research/bosses.md, "Oliver: the reward
// replacement"). The strings have static storage. A reload clears it.
struct BossRule {
  std::string_view defeat_symbol;
  std::string_view article;
  int32_t count = 0;
  // Keep the check for this character before withholding. A queued event can be lost on reload.
  bool (*keep_check)(ue::GameThread) noexcept = nullptr;
};

// On the game thread: the rule now, or none, which leaves every boss reward vanilla. Without the
// award guard (InstallBossHooks logs it at the first tick) the rule changes nothing.
void SetBossRule(ue::GameThread game_thread, std::optional<BossRule> rule_now);

// For the declarations suite. Zero if the hook is missing.
[[nodiscard]] memory::Address BossRewardImplementation();

#ifdef CVAP_DEV
// For the bosses suite. Checks the loaded instances and returns their count.
[[nodiscard]] Result<int> CheckBossRewardDispatch(ue::GameThread game_thread);

// For the performance suite. The template has no world or reward recipients.
[[nodiscard]] Result<void> CallBossRewardIdle(ue::GameThread game_thread, int calls);
#endif

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_BOSSES_H_
