// The development commands, sent through the hot-reload host's port (`task host -- <command>`):
// `engine`, `classes`, `dump`, `player`, `hang <seconds>`, `crash`. They run on the host's
// command thread; anything touching game objects goes to the game thread.
#pragma once

#include <gml/mod.hpp>

namespace cvap::dev {

// Registers the command handler; in on_shutdown, forgets the hooks the commands made (the host
// removes them).
void start_commands(const gml::mod::Host& host);
void stop_commands();

}  // namespace cvap::dev
