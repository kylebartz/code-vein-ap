// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Development diagnostics (dev builds only, README "Development"): a freeze watchdog and a log
// line for crashes.
//
// - The watchdog notices when the game thread stops ticking for kStallSeconds, logs its stack
//   through the host and writes a minidump to <the game exe's folder>/scripts/code-vein-ap-dumps.
//   It logs again when the ticks come back (a long load is a stall that ends).
// - A vectored exception handler logs crash-type exceptions (access violations and the like)
//   with the faulting thread's stack, before the game's own handler sees them: first-chance, so
//   one the game handles is logged too. UE's handler writes the crash's minidump (the game's
//   Saved/Crashes folder).
#ifndef SRC_DEV_INCLUDE_DEV_DIAGNOSTICS_H_
#define SRC_DEV_INCLUDE_DEV_DIAGNOSTICS_H_

#include "gml/mod.hpp"

namespace cvap::dev {

constexpr int kStallSeconds = 15;

// Starts the watchdog and the exception log. In OnInit, after the game thread
// (ue/game_thread.h).
void StartDiagnostics(const gml::mod::Host& host);

// In OnShutdown: waits for the watchdog's thread and removes the exception handler.
void StopDiagnostics();

}  // namespace cvap::dev

#endif  // SRC_DEV_INCLUDE_DEV_DIAGNOSTICS_H_
