// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_OUTBOUND_ROW_H_
#define SRC_AP_INCLUDE_AP_OUTBOUND_ROW_H_

#include <optional>
#include <string>

#include "gml/archipelago/location_cache.h"

namespace cvap::ap {

// Two UTF-8 labels beside the standard Archipelago app icon for every outbound reward.
struct OutboundRow {
  std::string item;
  std::string destination;
};

// Selects a confirmed send from the attached slot's Lookup. Own-world items keep their
// native presentation. Wait for both names before drawing anything.
[[nodiscard]] std::optional<OutboundRow> SelectOutboundRow(
    const std::optional<gml::archipelago::LocationContents>& contents);

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_OUTBOUND_ROW_H_
