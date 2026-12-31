// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_OUTBOUND_ROW_H_
#define SRC_AP_INCLUDE_AP_OUTBOUND_ROW_H_

#include <optional>
#include <string>

#include "gml/archipelago/location_cache.h"

#include "base/error.h"
#ifdef CVAP_DEV
#include "cv/display_item.h"
#endif
#include "ue/game_thread.h"

namespace cvap::ap {

// The item and destination are unformatted UTF-8 names. The native page supplies the icon and
// count.
struct OutboundRow {
  std::string item;
  std::string destination;
};

// Selects a confirmed send from the attached slot's Lookup. Own-world items keep their
// native presentation. Wait for both names before drawing anything.
[[nodiscard]] std::optional<OutboundRow> SelectOutboundRow(
    const std::optional<gml::archipelago::LocationContents>& contents);

// Validate both names and hand one consumed row to the native pickup page.
[[nodiscard]] Result<void> ShowOutboundPickup(ue::GameThread thread, const OutboundRow& row);

#ifdef CVAP_DEV
// One attempt for a confirmed local check after the caller consumes its ready row.
// The caller protects the new article through dispatch. A refusal never warrants a retry.
[[nodiscard]] Result<void> SubmitOutboundPickup(ue::GameThread thread, cv::DisplayItemScope& scope,
                                                cv::DisplayItemTarget target,
                                                const OutboundRow& row);
#endif

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_OUTBOUND_ROW_H_
