// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/outbound_row.h"

#include <format>
#include <optional>

#include "gml/archipelago/location_cache.h"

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

}  // namespace cvap::ap
