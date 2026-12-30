// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The development commands (`task host -- help` lists them), in the registry (registry.h). They
// run on the host's command thread; anything touching game objects goes to the game thread.
#ifndef SRC_DEV_INCLUDE_DEV_COMMANDS_H_
#define SRC_DEV_INCLUDE_DEV_COMMANDS_H_

#include "gml/mod.h"

namespace cvap::dev {

// Registers the command handler with the configuration snapshot for this load.
void StartCommands(const gml::mod::Host& host, bool configured);

}  // namespace cvap::dev

#endif  // SRC_DEV_INCLUDE_DEV_COMMANDS_H_
