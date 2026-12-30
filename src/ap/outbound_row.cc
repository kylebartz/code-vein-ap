// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/outbound_row.h"

#include <format>
#include <optional>
#include <string>

#include "gml/archipelago/location_cache.h"

#ifdef CVAP_DEV
#include "base/error.h"
#include "cv/display_item.h"
#include "ue/game_thread.h"
#include "ue/ue.h"
#endif

namespace cvap::ap {

std::optional<OutboundRow> SelectOutboundRow(
    const std::optional<gml::archipelago::LocationContents>& contents) {
  if (!contents || contents->own_world || contents->item_name.empty() ||
      contents->player_name.empty()) {
    return std::nullopt;
  }
  return OutboundRow{.item = contents->item_name,
                     .destination = std::format("Sent to {}", contents->player_name)};
}

#ifdef CVAP_DEV
Result<void> SubmitOutboundPickup(ue::GameThread thread, cv::DisplayItemScope& scope,
                                  cv::DisplayItemTarget target, const OutboundRow& row) {
  thread.Check();
  const auto label = std::format("{} — {}", row.item, row.destination);
  const auto text = ue::ToUtf16(label);
  if (row.item.empty() || row.destination.empty() || ue::ToUtf8(text) != label ||
      text.find_first_of(u"\r\n\v\f\u0085\u2028\u2029") != std::u16string::npos) {
    return Fail("invalid outbound pickup label");
  }

  return cv::SubmitDisplayItem(thread, scope, target, text);
}
#endif

}  // namespace cvap::ap
