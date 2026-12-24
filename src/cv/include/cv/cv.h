// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The game layer (docs/ARCHITECTURE.md): Code Vein's systems, one module each, which owns its
// declarations of the game's types (docs/standards/game-types.md) and its hooks, and exposes typed
// handles and events (cv/events.h). This header starts and stops the layer.
#ifndef SRC_CV_INCLUDE_CV_CV_H_
#define SRC_CV_INCLUDE_CV_CV_H_

#include <span>

#include "base/error.h"
#include "ue/declare.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// At the engine's first tick after the DLL loads (ue::StartGameThread's FirstTick): resolves every
// module's declarations, logging one line for each that didn't resolve, and installs the hooks of
// the modules whose declarations all did. Fails if a hook couldn't be installed.
[[nodiscard]] Result<void> OnFirstTick(ue::GameThread game_thread);

// Every tick, the first included, after OnFirstTick (ue::StartGameThread's EveryTick): reads the
// game's flow and emits what changed (cv/flow.h), and runs the flag journal's part of the tick
// (cv/progress.h).
void OnEveryTick(ue::GameThread game_thread);

// In OnShutdown: forgets the hooks, which the host removes after OnShutdown returns.
void Stop();

// Every module's declarations, for the inventory (the `types` command) and the in-game suite.
[[nodiscard]] std::span<ue::Declarations* const> Declarations();

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_CV_H_
