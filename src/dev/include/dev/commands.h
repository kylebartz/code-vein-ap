// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The development commands (`task host -- help` lists them), in the registry (registry.h). They
// run on the host's command thread; anything touching game objects goes to the game thread.
#ifndef SRC_DEV_INCLUDE_DEV_COMMANDS_H_
#define SRC_DEV_INCLUDE_DEV_COMMANDS_H_

#include "gml/mod.hpp"

namespace cvap::dev {

// Registers the command handler.
void StartCommands(const gml::mod::Host& host);

// In OnShutdown: forgets the hooks the commands made (the host removes them).
void StopCommands();

}  // namespace cvap::dev

#endif  // SRC_DEV_INCLUDE_DEV_COMMANDS_H_
