// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/player.h"

#include <atomic>
#include <cstdint>
#include <expected>
#include <format>

#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"
#include "cv/instance.h"
#include "cv/modules.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/hook.h"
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

  struct CharacterHelper : ue::Bind {
    explicit CharacterHelper(ue::Declarations& g) : Bind(g, "CharacterHelper") {}
    ue::StaticFunction<bool(ue::Object target)> is_dying{*this, "IsDying", {"target"}};
  } helper{group};
};

PlayerTypes& Types() {
  static auto& types = *new PlayerTypes;
  return types;
}

// The IsDying hook: on the game thread, for every call the game makes.
std::atomic<int> is_dying_calls{0};
std::atomic<memory::Address> is_dying_target{0};
std::atomic<int> is_dying_target_index{-1};  // its slot, to tell later whether it still exists
void CountIsDying(ue::Object target) {
  ++is_dying_calls;
  is_dying_target = target.Address();
  is_dying_target_index = target ? ue::ObjectIndex(target) : -1;
}
using IsDyingHook = ue::NativeHook<decltype(PlayerTypes::CharacterHelper::is_dying), &CountIsDying>;

}  // namespace

ue::Declarations& PlayerDeclarations() { return Types().group; }

Result<void> InstallPlayerHooks(const gml::mod::Host& host) {
  const Result<memory::Address> hooked = IsDyingHook::Install(host, Types().helper.is_dying);
  if (!hooked) return std::unexpected(hooked.error());
  host.Info("player: hooked CharacterHelper:IsDying's implementation at {:016X}", *hooked);
  return {};
}

void ForgetPlayerHooks() { IsDyingHook::Forget(); }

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

bool Player::Dying(ue::GameThread game_thread) const {
  return Types().helper.is_dying.Call(game_thread, character_);
}

IsDyingCalls SeenIsDyingCalls(ue::GameThread game_thread) {
  return {
      .implementation = IsDyingHook::Target(),
      .count = is_dying_calls,
      .last_target = ue::StillAt(game_thread, is_dying_target_index, ue::Object(is_dying_target))};
}

}  // namespace cvap::cv
