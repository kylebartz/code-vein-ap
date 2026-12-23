// The in-game tests (docs/standards/testing.md): suites that prove the engine assumptions in the
// running game, per build. The `test` command runs them and replies one line per suite:
//   pass <suite>
//   fail <suite>: <what was wrong>
//   skip <suite>: <why it couldn't run>
// `task game-test` (tools/game_test.py) runs them through the host, after a hot reload, and checks
// the list against tests/game/suites.txt.
#pragma once

#include "base/error.hpp"
#include "dev/registry.hpp"

namespace cvap::dev {

[[nodiscard]] Result<void> run_game_tests(const Call& call);

}  // namespace cvap::dev
