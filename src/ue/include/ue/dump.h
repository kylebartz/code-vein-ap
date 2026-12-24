// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// A dump of the engine's types as reflection sees them: classes and structs with their sizes,
// properties and functions, and enums. A research aid, compared with the Dumper-7 SDK by
// tools/sdk_diff.py; the format is described there.
#ifndef SRC_UE_INCLUDE_UE_DUMP_H_
#define SRC_UE_INCLUDE_UE_DUMP_H_

#include <span>
#include <string>

#include "ue/declare.h"
#include "ue/game_thread.h"

namespace cvap::ue {

// The dump as text, one record per line. It reads every type in place.
[[nodiscard]] std::string DumpTypes(GameThread game_thread);

// The inventory: what `groups` declare and what each declaration resolved to, in the dump's format
// with only the declared members (so tools/sdk_diff.py --declared compares just those), and before
// each type's records and each member's a record of its own that the comparison skips:
//
//   group  <name>  <ok, or why it is refused>
//   decl   <Class, Class.Property or Class:Function>  <as declared>  <ok, or why it didn't resolve>
//   decl   <Enum>  enum  <ok, or what differs>
//
// An enum the group's members use follows its binds, with all the game's values.
[[nodiscard]] std::string DumpDeclarations(GameThread game_thread,
                                           std::span<Declarations* const> groups);

}  // namespace cvap::ue

#endif  // SRC_UE_INCLUDE_UE_DUMP_H_
