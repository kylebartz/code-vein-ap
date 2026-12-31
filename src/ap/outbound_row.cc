// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/outbound_row.h"

#include <algorithm>
#include <expected>
#include <optional>
#include <string>

#include "gml/archipelago/location_cache.h"

#include "base/error.h"
#include "cv/display_item.h"
#include "cv/grants.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::ap {

std::optional<OutboundRow> SelectOutboundRow(
    const std::optional<gml::archipelago::LocationContents>& contents) {
  if (!contents || contents->own_world || contents->item_name.empty() ||
      contents->player_name.empty()) {
    return std::nullopt;
  }
  return OutboundRow{.item = contents->item_name, .destination = contents->player_name};
}

[[nodiscard]] static Result<std::u16string> PickupText(const OutboundRow& row) {
  const auto label = cv::SendLabel(row.item, row.destination);
  auto text = ue::ToUtf16(label);
  if (row.item.empty() || row.destination.empty() || ue::ToUtf8(text) != label ||
      std::ranges::any_of(text, [](char16_t ch) {
        return ch < 32 || (ch >= 127 && ch <= 159) || ch == u'\u2028' || ch == u'\u2029';
      })) {
    return Fail("invalid outbound pickup label");
  }
  return text;
}

Result<void> ShowOutboundPickup(ue::GameThread thread, const OutboundRow& row) {
  const auto text = PickupText(row);
  if (!text) return std::unexpected(text.error());
  return cv::ShowPickupLabel(thread, *text);
}

#ifdef CVAP_DEV
Result<void> SubmitOutboundPickup(ue::GameThread thread, cv::DisplayItemScope& scope,
                                  cv::DisplayItemTarget target, const OutboundRow& row) {
  thread.Check();
  const auto text = PickupText(row);
  if (!text) return std::unexpected(text.error());
  return cv::SubmitDisplayItem(thread, scope, target, *text);
}
#endif

}  // namespace cvap::ap
