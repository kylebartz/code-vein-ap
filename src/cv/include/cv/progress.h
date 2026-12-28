// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The progress flags: the game instance's UGameProgressFlagTable (AppGameInstance's
// GameProgressFlagTable), read in place. BoolMap holds the flags that are set or not, by symbol
// (bosses, story, items picked up: research/README.md's progress flags row), ValMap the numbered
// ones.
//
// The module also keeps the flag journal: it hooks the setters the game's logic writes a flag
// through (AppSaveManager:SetGameProgress and SetGameProgressInt), compares each write with a copy
// of the table (cv/flag_copy.h) and emits the flags that changed (cv/events.h); a pass over the
// whole table every 5 s in the world, and after each transition, finds the changes no hook saw.
// Loads and a new game replace the table without a change being reported (cv/flow.h).
#ifndef SRC_CV_INCLUDE_CV_PROGRESS_H_
#define SRC_CV_INCLUDE_CV_PROGRESS_H_

#include <cstdint>
#include <string_view>

#include "base/error.h"
#include "cv/flag_copy.h"
#include "cv/flag_journal.h"
#include "ue/containers.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

// A handle to the table; its maps are read through it on the game thread.
class ProgressFlags {
 public:
  // The game instance's table; an empty handle while there is none. Fails if the module's
  // declarations didn't resolve.
  [[nodiscard]] static Result<ProgressFlags> Find(ue::GameThread game_thread);

  constexpr ProgressFlags() = default;
  constexpr explicit operator bool() const { return static_cast<bool>(table_); }

  [[nodiscard]] ue::TMap<ue::FString, bool> Bools() const;
  [[nodiscard]] ue::TMap<ue::FString, int32_t> Values() const;

 private:
  constexpr explicit ProgressFlags(ue::Object table) : table_(table) {}

  ue::Object table_;
};

// Whether the game reports `symbol` set, through AppSaveManager:CheckGameProgress with the game
// instance `instance` as the world context: a BoolMap flag or a MainProgress symbol the game
// evaluates; false for one unset or unknown alike. Fails if the module's declarations didn't
// resolve.
[[nodiscard]] Result<bool> CheckProgress(ue::GameThread game_thread, ue::Object instance,
                                         std::u16string_view symbol);

// What the flag journal saw since the DLL loaded (cv/flag_journal.h), with the hooks.
[[nodiscard]] FlagWrites SeenFlagWrites(ue::GameThread game_thread);

#ifdef CVAP_DEV
// Writes a progress symbol through the save manager in an offline field.
[[nodiscard]] Result<void> SetFlag(ue::GameThread game_thread, std::string_view symbol, bool value);

// Reads a progress symbol through the save manager in an offline field, without writing it:
// false for an unset and an unknown symbol alike.
[[nodiscard]] Result<bool> CheckFlag(ue::GameThread game_thread, std::string_view symbol);

// Reapplies progress to the loaded level actors. Returns how many loaders were called.
[[nodiscard]] Result<int> ReloadProgress(ue::GameThread game_thread);
#endif

// For the in-game suite: writes `symbol` of `map` back with the value it holds, `times` times,
// through SetGameProgress or SetGameProgressInt as the game's logic calls them, so the hook sees
// each write and nothing changes. Fails if the map has no such flag.
[[nodiscard]] Result<void> RewriteFlag(ue::GameThread game_thread, FlagMap map,
                                       std::u16string_view symbol, int times);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_PROGRESS_H_
