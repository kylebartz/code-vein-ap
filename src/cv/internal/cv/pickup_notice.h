// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INTERNAL_CV_PICKUP_NOTICE_H_
#define SRC_CV_INTERNAL_CV_PICKUP_NOTICE_H_

#include <cstdint>
#include <expected>

#include "base/error.h"
#include "cv/pickups.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

// The shared HUD Blueprint implements this interface once the field has loaded.
// Steam SDK FieldIndicatorUIComponentIF, research/native-ui.md, "Display item handoff".
struct PickupNotice : ue::Bind {
  explicit PickupNotice(ue::Declarations& group) : Bind(group, "FieldIndicatorUIComponentIF") {}
  ue::MemberFunction<bool(ue::Object, int32_t, ArmamentDegenerationBuildType, int32_t)> notify{
      *this, "NotifyItemGet", {"Item", "Count", "DegenerationType", "Grind"}};

  [[nodiscard]] Result<void> Show(ue::GameThread thread, ue::Object indicator, ue::Object item,
                                  int32_t count) const {
    const auto shown = notify.CallOnReceiver(thread, indicator, item, count,
                                             ArmamentDegenerationBuildType::kNone, 0);
    if (!shown) return std::unexpected(shown.error());
    if (!*shown) return Fail("the game declined the pickup notice");
    return {};
  }
};

}  // namespace cvap::cv
#endif  // SRC_CV_INTERNAL_CV_PICKUP_NOTICE_H_
