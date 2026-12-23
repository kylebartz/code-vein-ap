// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The in-game tests (docs/standards/testing.md): suites that prove the engine assumptions in the
// running game, per build. The `test` command runs them and replies one line per suite:
//   pass <suite>
//   fail <suite>: <what was wrong>
//   skip <suite>: <why it couldn't run>
// `task game-test` (tools/game_test.py) runs them through the host, after a hot reload, and checks
// the list against tests/game/suites.txt.
#ifndef SRC_DEV_INCLUDE_DEV_GAME_TESTS_H_
#define SRC_DEV_INCLUDE_DEV_GAME_TESTS_H_

#include "base/error.h"
#include "dev/registry.h"

namespace cvap::dev {

// Runs every suite and replies with a line per suite: pass, fail (and why) or skip (and why).
[[nodiscard]] Result<void> RunGameTests(const Call& call);

}  // namespace cvap::dev

#endif  // SRC_DEV_INCLUDE_DEV_GAME_TESTS_H_
