// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The journal: every event the game layer emits (cv/events.h), one line each in the mod's log, for
// a tool to turn a playthrough into a table (#9). A line is the prefix "journal ", the event's
// name, then its fields as key=value, the tick first:
//
//   journal PlayerDied tick=48211 character=BP_Player_C_0 level=MainGame
//
// A value that is empty or holds a space, '"', '\\', '=' or a control character is quoted, with
// \" \\ \n \r \t and \xNN escapes inside.
#ifndef SRC_DEV_INCLUDE_DEV_JOURNAL_H_
#define SRC_DEV_INCLUDE_DEV_JOURNAL_H_

#include <string>

#include "cv/events.h"

namespace cvap::dev {

// The line for `event`, without the log's own prefix.
[[nodiscard]] std::string JournalLine(const cv::Event& event);

// From OnInit and OnShutdown: subscribe to the game layer's events, logging each line through the
// current host, and stop.
void StartJournal();
void StopJournal();

}  // namespace cvap::dev

#endif  // SRC_DEV_INCLUDE_DEV_JOURNAL_H_
