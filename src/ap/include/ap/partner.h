// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The room's `partner` option in the game (docs/scope.md, "Partner"): with `none`, a partner the
// player chose or brought into Ruined City Underground is set aside the way the game's own "no
// partner" choice does it, with a notice; the partners the Underground's scenes set stay. Nothing
// changes with `vanilla`, in a room generated before the option, with an unreadable option, in the
// #19 rig, outside the Underground, or for a character outside Archipelago.
#ifndef SRC_AP_INCLUDE_AP_PARTNER_H_
#define SRC_AP_INCLUDE_AP_PARTNER_H_

#include <cstdint>
#include <optional>
#include <string_view>

#include "ap/generated.h"
#include "cv/partner.h"
#include "ue/ue.h"

namespace cvap::ap {

// The notice shown when the mod sets a partner aside.
inline constexpr std::u16string_view kPartnerNotice =
    u"This Archipelago room plays without a partner (partner: none).";

// Whether the partner should be set aside now: the room says none, the current field is known to
// be the Underground, and the partner is neither absent nor the story's.
[[nodiscard]] bool ShouldSetPartnerAside(std::optional<PartnerSetting> setting,
                                         std::optional<bool> underground, cv::PartnerRole role);

// The partner the mod reset, whose actor it takes out after the native menu's delay.
struct PartnerRemoval {
  ue::Object player;
  ue::Object instance;
  uint64_t changes = 0;  // cv::PartnerChanges() when it was reset
};

// Whether the delayed BuddyInstanceDestroy may still run: the same player and partner actor, no
// partner set since (by the game or a scene), the room still says none and the field is still
// known to be the Underground.
[[nodiscard]] bool RemovalStillDue(const PartnerRemoval& removal,
                                   std::optional<PartnerSetting> setting,
                                   const cv::PartnerReading& now, uint64_t changes);

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_PARTNER_H_
