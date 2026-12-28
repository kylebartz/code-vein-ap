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

  ue::Bind app_game_instance{group, "AppGameInstance"};
};

// The game's singleton, which holds its definition tables (Dumper-7 SDK and
// research/prior-art.md): its own group, so the game instance doesn't wait on it.
struct SingletonTypes {
  ue::Declarations group{"game singleton"};

  struct Engine : ue::Bind {
    explicit Engine(ue::Declarations& g) : Bind(g, "Engine") {}
    ue::Field<ue::Object> game_singleton{*this, "GameSingleton"};
  } engine{group};

  struct AppGameSingleton : ue::Bind {
    explicit AppGameSingleton(ue::Declarations& g) : Bind(g, "AppGameSingleton") {}
    ue::Field<ue::Object> checkpoints{*this, "CheckPointDefinition"};
  } singleton{group};
};

// The game's world-context HUD lookup, used by checkpoints and pickup notices.
struct HudTypes {
  ue::Declarations group{"hud"};
  ue::Bind utility{group, "Utility"};
  ue::StaticFunction<ue::Object(ue::Object)> hud{utility, "GetHUD", {"WorldContextObject"}};
};

SingletonTypes& Singleton() {
  static auto& types = *new SingletonTypes;
  return types;
}

HudTypes& Hud() {
  static auto& types = *new HudTypes;
  return types;
}

#ifdef CVAP_DEV
struct WorldTypes {
  ue::Declarations group{"world"};

  struct GameEngine : ue::Bind {
    explicit GameEngine(ue::Declarations& g) : Bind(g, "GameEngine") {}
    ue::Field<ue::Object> game_viewport{*this, "GameViewport"};
  } game_engine{group};

  // The viewport gives the current world even when other maps still have objects in memory
  // (Dumper-7 SDK, Engine.GameViewportClient).
  struct GameViewportClient : ue::Bind {
    explicit GameViewportClient(ue::Declarations& g) : Bind(g, "GameViewportClient") {}
    ue::Field<ue::Object> world{*this, "World"};
  } viewport{group};
};

WorldTypes& World() {
  static auto& types = *new WorldTypes;
  return types;
}
#endif

InstanceTypes& Types() {
  static auto& types = *new InstanceTypes;
  return types;
}

}  // namespace

ue::Declarations& InstanceDeclarations() { return Types().group; }

ue::Declarations& HudDeclarations() { return Hud().group; }

Result<ue::Object> GameInstance(ue::GameThread game_thread) {
  const InstanceTypes& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) {
    return std::unexpected(ready.error());
  }

  const ue::Object engine = ue::Engine(game_thread);
  if (!types.game_engine.Is(engine)) return ue::Object();
  const ue::Object instance = types.game_engine.game_instance.Read(engine);
  if (instance && !types.app_game_instance.Is(instance)) {
    return Fail(std::format("the game instance {} isn't an AppGameInstance", ue::Path(instance)));
  }
  return instance;
}

ue::Declarations& SingletonDeclarations() { return Singleton().group; }

Result<ue::Object> CheckPointDefinitions(ue::GameThread game_thread) {
  const SingletonTypes& types = Singleton();
  if (const Result<void> ready = types.group.Ready(); !ready) {
    return std::unexpected(ready.error());
  }

  const ue::Object singleton = types.engine.game_singleton.Read(ue::Engine(game_thread));
  if (!types.singleton.Is(singleton)) return ue::Object();
  return types.singleton.checkpoints.Read(singleton);
}

Result<ue::Object> GameHud(ue::GameThread game_thread, ue::Object world_context) {
  const HudTypes& types = Hud();
  if (const auto ready = types.group.Ready(); !ready) return std::unexpected(ready.error());
  return types.hud.Call(game_thread, world_context);
}

#ifdef CVAP_DEV
ue::Declarations& WorldDeclarations() { return World().group; }

Result<ue::Object> GameWorld(ue::GameThread game_thread) {
  const WorldTypes& types = World();
  if (const Result<void> ready = types.group.Ready(); !ready) {
    return std::unexpected(ready.error());
  }
  const ue::Object engine = ue::Engine(game_thread);
  if (!types.game_engine.Is(engine)) return ue::Object();
  const ue::Object viewport = types.game_engine.game_viewport.Read(engine);
  if (!types.viewport.Is(viewport)) return ue::Object();
  return types.viewport.world.Read(viewport);
}
#endif

}  // namespace cvap::cv
