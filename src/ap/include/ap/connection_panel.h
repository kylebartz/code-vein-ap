// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_CONNECTION_PANEL_H_
#define SRC_AP_INCLUDE_AP_CONNECTION_PANEL_H_

#include "cv/connection_panel.h"
#include "ue/game_thread.h"

#ifdef CVAP_DEV
namespace cvap::ap {

// Only the saved pair, empty on any other state. Never includes server status.
[[nodiscard]] cv::PanelCaption ReadStatsPreview(ue::GameThread game_thread);

// Text for a fresh field panel. Read once on opening in a queued game-thread job.
[[nodiscard]] cv::PanelCaption ReadConnectionPanelText(ue::GameThread game_thread);

}  // namespace cvap::ap
#endif

#endif  // SRC_AP_INCLUDE_AP_CONNECTION_PANEL_H_
