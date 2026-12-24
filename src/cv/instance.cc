// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/instance.h"

#include <expected>
#include <format>

#include "base/error.h"
#include "cv/modules.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

namespace {

// Made on first use and never destroyed (ue/declare.h).
struct InstanceTypes {
  ue::Declarations group{"instance"};

  struct GameEngine : ue::Bind {  // UGameEngine; the engine object is the game's UAppGameEngine
    explicit GameEngine(ue::Declarations& g) : Bind(g, "GameEngine") {}
    ue::Field<ue::Object> game_instance{*this, "GameInstance"};
  } game_engine{group};

  struct AppGameInstance : ue::Bind {
    explicit AppGameInstance(ue::Declarations& g) : Bind(g, "AppGameInstance") {}
  } app_game_instance{group};
};

InstanceTypes& Types() {
  static auto& types = *new InstanceTypes;
  return types;
}

}  // namespace

ue::Declarations& InstanceDeclarations() { return Types().group; }

Result<ue::Object> GameInstance(ue::GameThread game_thread) {
  const InstanceTypes& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) {
    return std::unexpected(ready.error());
  }

  const ue::Object engine = ue::FindEngineObject(game_thread);
  if (!types.game_engine.Is(engine)) return ue::Object();
  const ue::Object instance = types.game_engine.game_instance.Read(engine);
  if (instance && !types.app_game_instance.Is(instance)) {
    return Fail(std::format("the game instance {} isn't an AppGameInstance", ue::Path(instance)));
  }
  return instance;
}

}  // namespace cvap::cv
