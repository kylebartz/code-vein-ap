// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/checkpoints.h"

#include <cstdint>
#include <expected>
#include <format>

#include "base/error.h"
#include "cv/flow.h"
#include "cv/modules.h"
#include "cv/player.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

namespace {

// The checkpoint UI and definition tables (Dumper-7 SDK and research/prior-art.md).
struct CheckPointTypes {
  ue::Declarations group{"checkpoints"};

  struct Engine : ue::Bind {
    explicit Engine(ue::Declarations& g) : Bind(g, "Engine") {}
    ue::Field<ue::Object> game_singleton{*this, "GameSingleton"};
  } engine{group};

  struct AppGameSingleton : ue::Bind {
    explicit AppGameSingleton(ue::Declarations& g) : Bind(g, "AppGameSingleton") {}
    ue::Field<ue::Object> checkpoints{*this, "CheckPointDefinition"};
  } singleton{group};

  struct CheckPointDefinitionAsset : ue::Bind {
    explicit CheckPointDefinitionAsset(ue::Declarations& g)
        : Bind(g, "CheckPointDefinitionAsset") {}
    ue::StaticFunction<int32_t(ue::Object, ue::Object)> get_field_count{
        *this, "GetFieldCount", {"WorldContextObject", "Asset"}};
    ue::StaticFunction<int32_t(ue::Object, ue::Object, int32_t)> get_checkpoint_count{
        *this, "GetCheckPointCount", {"WorldContextObject", "Asset", "FieldID"}};
  } definitions{group};

  struct Utility : ue::Bind {
    explicit Utility(ue::Declarations& g) : Bind(g, "Utility") {}
    ue::StaticFunction<ue::Object(ue::Object)> get_hud{*this, "GetHUD", {"WorldContextObject"}};
  } utility{group};

  struct CheckPointUIComponent : ue::Bind {
    explicit CheckPointUIComponent(ue::Declarations& g) : Bind(g, "CheckPointUIComponent") {}
    ue::MemberFunction<void(int32_t, int32_t)> request_spawn{
        *this, "RequestPlayerSpawnToCheckPoint", {"FieldID", "PointIndex"}};
  } ui{group};
};

CheckPointTypes& Types() {
  static auto& types = *new CheckPointTypes;
  return types;
}

[[nodiscard]] Result<void> CheckDestination(ue::GameThread game_thread, ue::Object context,
                                            int32_t field, int32_t point) {
  const CheckPointTypes& types = Types();
  const ue::Object singleton = types.engine.game_singleton.Read(ue::Engine(game_thread));
  if (!types.singleton.Is(singleton)) return Fail("the game singleton is unavailable");
  const ue::Object asset = types.singleton.checkpoints.Read(singleton);
  if (!types.definitions.Is(asset)) return Fail("the checkpoint definitions are unavailable");

  if (field < 0 || field >= types.definitions.get_field_count.Call(game_thread, context, asset)) {
    return Fail(std::format("unknown checkpoint field {}", field));
  }
  if (point < 0 ||
      point >= types.definitions.get_checkpoint_count.Call(game_thread, context, asset, field)) {
    return Fail(std::format("unknown point {} in checkpoint field {}", point, field));
  }
  return {};
}

}  // namespace

ue::Declarations& CheckPointDeclarations() { return Types().group; }

Result<void> Teleport(ue::GameThread game_thread, int32_t field, int32_t point) {
  const CheckPointTypes& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) return ready;
  if (const Result<void> offline = RequireOfflineField(game_thread); !offline) {
    return std::unexpected(offline.error());
  }
  const Result<Player> player = Player::Find(game_thread);
  if (!player) return std::unexpected(player.error());
  if (!*player) return Fail("no player character");

  const ue::Object character = player->Character();
  if (const Result<void> valid = CheckDestination(game_thread, character, field, point); !valid) {
    return valid;
  }

  const ue::Object hud = types.utility.get_hud.Call(game_thread, character);
  if (!hud) return Fail("the player HUD is unavailable");
  const Result<ue::Object> controller =
      FindComponent(game_thread, hud, ue::Class(types.ui.Type().Address()));
  if (!controller) return std::unexpected(controller.error());
  if (!types.ui.Is(*controller)) return Fail("the checkpoint UI component is unavailable");
  types.ui.request_spawn.Call(game_thread, *controller, field, point);
  return {};
}

}  // namespace cvap::cv
