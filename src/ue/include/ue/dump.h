// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// A dump of the engine's types as reflection sees them: classes and structs with their sizes,
// properties and functions, and enums. A research aid, compared with the Dumper-7 SDK by
// tools/sdk_diff.py; the format is described there.
#ifndef SRC_UE_INCLUDE_UE_DUMP_H_
#define SRC_UE_INCLUDE_UE_DUMP_H_

#include <string>

#include "ue/game_thread.h"

namespace cvap::ue {

// The dump as text, one record per line. It reads every type in place.
[[nodiscard]] std::string DumpTypes(GameThread game_thread);

}  // namespace cvap::ue

#endif  // SRC_UE_INCLUDE_UE_DUMP_H_
