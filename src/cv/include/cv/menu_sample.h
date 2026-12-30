// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// A single development reading of the stock field menu and Status child.
#ifndef SRC_CV_INCLUDE_CV_MENU_SAMPLE_H_
#define SRC_CV_INCLUDE_CV_MENU_SAMPLE_H_

#include <cstdint>

#include "base/error.h"
#include "ue/game_thread.h"

#ifdef CVAP_DEV
namespace cvap::cv {

// Only a successful lookup returning null means absent. Keep each flag independent.
struct MenuReading {
  enum class State : uint8_t { kUnreadable, kAbsent, kPresent };
  State state = State::kUnreadable;
  bool active = false;
  bool open = false;
  bool visible = false;
  bool top = false;
  bool opening = false;
  bool closing = false;
  bool returning = false;
};

struct MenuSample {
  enum class Selection : uint8_t { kNotRead, kUnreadable, kNone, kStatus, kExit, kOther };
  MenuReading field;
  MenuReading status;
  Selection selection = Selection::kNotRead;
};

// Requires a quiet Offline field. Reads selection only on a settled field menu.
[[nodiscard]] Result<MenuSample> ReadMenuSample(ue::GameThread game_thread);

}  // namespace cvap::cv
#endif

#endif  // SRC_CV_INCLUDE_CV_MENU_SAMPLE_H_
