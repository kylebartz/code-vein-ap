// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The progress flags: the game instance's UGameProgressFlagTable (AppGameInstance's
// GameProgressFlagTable), read in place. BoolMap holds the flags that are set or not, by symbol
// (bosses, story, items picked up: research/README.md's progress flags row), ValMap the numbered
// ones. The observers of #6 are built on it.
#ifndef SRC_CV_INCLUDE_CV_PROGRESS_H_
#define SRC_CV_INCLUDE_CV_PROGRESS_H_

#include <cstdint>

#include "base/error.h"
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

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_PROGRESS_H_
