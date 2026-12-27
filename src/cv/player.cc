// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/player.h"

#include <cstdint>
#include <expected>
#include <format>

#include "base/error.h"
#include "cv/instance.h"
#include "cv/modules.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

namespace {

// Made on first use and never destroyed (ue/declare.h).
struct PlayerTypes {
  ue::Declarations group{"player"};

  struct HumanCommonBase : ue::Bind {
    explicit HumanCommonBase(ue::Declarations& g) : Bind(g, "HumanCommonBase") {}
  } human{group};

  struct GameplayStatics : ue::Bind {
    explicit GameplayStatics(ue::Declarations& g) : Bind(g, "GameplayStatics") {}
    ue::StaticFunction<ue::Object(ue::Object world_context, int32_t player_index)>
        get_player_character{*this, "GetPlayerCharacter", {"WorldContextObject", "PlayerIndex"}};
  } statics{group};
};

PlayerTypes& Types() {
  static auto& types = *new PlayerTypes;
  return types;
}

}  // namespace

ue::Declarations& PlayerDeclarations() { return Types().group; }

Result<Player> Player::Find(ue::GameThread game_thread) {
  const PlayerTypes& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) {
    return std::unexpected(ready.error());
  }
  const Result<ue::Object> instance = GameInstance(game_thread);
  if (!instance) return std::unexpected(instance.error());
  if (!*instance) return Player();

  const ue::Object character = types.statics.get_player_character.Call(game_thread, *instance, 0);
  if (!character) return Player();
  if (!types.human.Is(character)) {
    return Fail(
        std::format("the player character {} isn't a HumanCommonBase", ue::Path(character)));
  }
  return Player(character);
}

// The prologue's pawn class (research/granting.md, research/engine.md).
bool Player::InPrologue() const {
  // std-exception: game-types -- a Blueprint pawn class, identified by name and never bound.
  return character_ && ue::ClassName(character_) == "BP_Player_Tutorial_C";
}

}  // namespace cvap::cv
