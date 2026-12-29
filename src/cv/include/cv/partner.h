// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The player's AI partner ("buddy"): which one the game has set, whether the Underground's story
// set it, and the native controls that set it aside (research/story-order.md, "Partner").
//
// The game keeps the partner as an ECharacterActionNPCType on the player (CharacterHelper:GetBuddy,
// 255 for none) and spawns its actor separately (GetBuddyInstance). Its own "no partner" choice
// (WDT_BuddySelectMenu and BP_ScenarioWithBuddyChangeFunc, ChangeBuddy) calls ResetBuddy, then
// BuddyInstanceDestroy 0.5 s later: ResetBuddy alone left the actor in the field until the next
// respawn (research/engine.md, "Natural combat and NPC revive").
#ifndef SRC_CV_INCLUDE_CV_PARTNER_H_
#define SRC_CV_INCLUDE_CV_PARTNER_H_

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

#include "base/error.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

// The game's ECharacterActionNPCType, the values the Underground's scenes and the menu name
// (Dumper-7 SDK). 255 is the menu's and GetBuddy's "no partner"; the enum names no such value.
enum class Buddy : uint8_t {
  kLouis = 0,
  kOliver = 6,
};
inline constexpr uint8_t kNoBuddy = 255;

}  // namespace cvap::cv

template <>
struct cvap::ue::GameEnum<cvap::cv::Buddy> {
  using E = cvap::cv::Buddy;
  static constexpr std::string_view kName = "ECharacterActionNPCType";
  static constexpr std::array<EnumValueName<E>, 2> kValues = {
      {{E::kLouis, "Louis"}, {E::kOliver, "Oliver"}}};
};

namespace cvap::cv {

enum class PartnerRole : uint8_t {
  kNone,    // no partner is set
  kStory,   // a partner an Underground scene may have set, which the mod leaves alone
  kChosen,  // any other partner: one the player picked or brought in
};

// Who may have set `buddy` (an ECharacterActionNPCType value), given whether the Underground's
// lane has ended (`lane_ended`, e02100: the transfer to Home Base): where it is uncertain, the
// story (research/story-order.md, "Partner"). Oliver is set by e01300 and offered by the Mistle
// menu while e01500 is unset ("Partner choice"), and flag-only story jumps have left him an ally
// after his release (research/progress-flags.md), so he is always the story's. Louis is the story's
// until e02100: e01700 and e01806 set him at their start, before or without writing their own
// symbol, so no earlier symbol can tell. Any other partner, or Louis after e02100, is chosen.
[[nodiscard]] constexpr PartnerRole ClassifyPartner(uint8_t buddy, bool lane_ended) {
  if (buddy == kNoBuddy) return PartnerRole::kNone;
  if (buddy == static_cast<uint8_t>(Buddy::kOliver)) return PartnerRole::kStory;
  if (buddy == static_cast<uint8_t>(Buddy::kLouis) && !lane_ended) return PartnerRole::kStory;
  return PartnerRole::kChosen;
}

// The partner as the game has it now, read on the game thread.
struct PartnerReading {
  ue::Object player;
  ue::Object instance;  // the partner's actor, empty if none is spawned
  uint8_t buddy = kNoBuddy;
  // Whether the current field is Ruined City Underground: empty when either field name didn't
  // resolve, so the caller does nothing.
  std::optional<bool> underground;
  bool lane_ended = false;  // e02100, as ClassifyPartner takes it
};

// Reads the live player's partner, its field and e02100; empty without a player.
[[nodiscard]] Result<std::optional<PartnerReading>> ReadPartner(ue::GameThread game_thread);

// The first half of the native "no partner" choice: ResetBuddy on `player`.
[[nodiscard]] Result<void> ResetPartner(ue::GameThread game_thread, ue::Object player);

// The second half, BuddyInstanceDestroy on `player`, which takes the partner's actor out of the
// field.
[[nodiscard]] Result<void> DestroyPartnerInstance(ue::GameThread game_thread, ue::Object player);

// Shows `message` in the field HUD's native popup (research/native-ui.md, "Popup message").
[[nodiscard]] Result<void> ShowPartnerNotice(ue::GameThread game_thread,
                                             std::u16string_view message);

// How many times the game has called CharacterHelper:SetBuddy since the hook went in: a choice
// in the menu or a scene. The hook only counts (docs/standards/performance.md).
[[nodiscard]] uint64_t PartnerChanges();

#ifdef CVAP_DEV
// For the performance suite: runs the SetBuddy hook's timed observer `calls` times with no target,
// which it doesn't count, without the game's SetBuddy. Fails if the hook isn't in.
[[nodiscard]] Result<void> CallSetBuddyObserverIdle(ue::GameThread game_thread, int calls);
#endif

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_PARTNER_H_
