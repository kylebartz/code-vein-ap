// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/progress.h"

#include <cstdint>
#include <expected>

#include "base/error.h"
#include "cv/instance.h"
#include "cv/modules.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

namespace {

// Made on first use and never destroyed (ue/declare.h).
struct ProgressTypes {
  ue::Declarations group{"progress"};

  struct AppGameInstance : ue::Bind {
    explicit AppGameInstance(ue::Declarations& g) : Bind(g, "AppGameInstance") {}
    ue::Field<ue::Object> table{*this, "GameProgressFlagTable"};
  } instance{group};

  struct GameProgressFlagTable : ue::Bind {
    explicit GameProgressFlagTable(ue::Declarations& g) : Bind(g, "GameProgressFlagTable") {}
    ue::Field<ue::TMap<ue::FString, bool>> bool_map{*this, "BoolMap"};
    ue::Field<ue::TMap<ue::FString, int32_t>> val_map{*this, "ValMap"};
  } table{group};
};

ProgressTypes& Types() {
  static auto& types = *new ProgressTypes;
  return types;
}

}  // namespace

ue::Declarations& ProgressDeclarations() { return Types().group; }

Result<ProgressFlags> ProgressFlags::Find(ue::GameThread game_thread) {
  const ProgressTypes& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) {
    return std::unexpected(ready.error());
  }
  const Result<ue::Object> instance = GameInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  if (!*instance) return ProgressFlags();
  return ProgressFlags(types.instance.table.Read(*instance));
}

ue::TMap<ue::FString, bool> ProgressFlags::Bools() const {
  return Types().table.bool_map.Read(table_);
}

ue::TMap<ue::FString, int32_t> ProgressFlags::Values() const {
  return Types().table.val_map.Read(table_);
}

}  // namespace cvap::cv
