// A dump of the engine's types as reflection sees them: classes and structs with their sizes,
// properties and functions, and enums. A research aid, compared with the Dumper-7 SDK by
// tools/sdk_diff.py; the format is described there.
#pragma once

#include <string>

#include "ue/game_thread.hpp"

namespace cvap::ue {

// The dump as text, one record per line. It reads every type in place.
[[nodiscard]] std::string dump_types(GameThread game_thread);

}  // namespace cvap::ue
