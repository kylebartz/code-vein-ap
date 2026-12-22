// A dump of the engine's types as reflection sees them: classes and structs with their sizes,
// properties and functions, and enums. A research aid, compared with the Dumper-7 SDK by
// tools/sdk_diff.py; the format is described there.
#pragma once

#include <string>

namespace cvap::ue {

// The dump as text, one record per line. Game thread only (it reads every type in place).
std::string dump_types();

}  // namespace cvap::ue
