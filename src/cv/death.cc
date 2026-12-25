// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/death.h"

#include <atomic>
#include <cstdint>
#include <expected>

#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"
#include "cv/events.h"
#include "cv/modules.h"
#ifdef CVAP_DEV
#include "cv/flow.h"
#include "cv/player.h"
#endif
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/hook.h"
#include "ue/ue.h"

// static rather than an anonymous namespace where a lambda goes into std::function: its type name
// ends up in the DLL (README, "Releases").
namespace cvap::cv {

namespace {

// Made on first use and never destroyed (ue/declare.h).
struct DeathTypes {
  ue::Declarations group{"death"};

  struct AIDataManager : ue::Bind {
    explicit AIDataManager(ue::Declarations& g) : Bind(g, "AIDataManager") {}
    ue::StaticFunction<void(ue::Object world_context, ue::Object target)> on_player_death{
        *this, "OnPlayerDeath", {"WorldContextObject", "target"}};
  } manager{group};

  // Kills a character (research/engine.md, "The player character across a death"): what #8's
  // kill command calls.
  struct CharacterHelper : ue::Bind {
    explicit CharacterHelper(ue::Declarations& g) : Bind(g, "CharacterHelper") {}
    ue::StaticFunction<bool(ue::Object target, CharacterDownType down_type,
                            bool is_skip_death_animation, bool is_force)>
        try_execute_death{
            *this, "TryExecuteDeath", {"target", "DownType", "IsSkipDeathAnimation", "IsForce"}};
  } helper{group};
};

DeathTypes& Types() {
  static auto& types = *new DeathTypes;
  return types;
}

std::atomic<int> deaths{0};

}  // namespace

// The job the hook queues, a tick or more later: the character is still there (the death
// animation keeps it about 10 s, research/engine.md, "The player character across a death"),
// found again by its slot.
static void EmitDeath(ue::GameThread game_thread, uint64_t tick, int index,
                      memory::Address address) {
  PlayerDied died;
  if (const ue::Object character = ue::StillAt(game_thread, index, ue::Object(address))) {
    died.character = ue::ObjectName(character);
    died.level = ue::ObjectName(ue::Outer(ue::Outer(character)));  // its Level's World
  } else {
    gml::mod::CurrentHost().Error("death: the dying character was gone before its job ran");
  }
  Emit(game_thread, {.tick = tick, .data = died});
}

// The hook's observer, on the game thread: records and queues, nothing more
// (docs/standards/performance.md). The game passed the dying character as both arguments; the
// performance suite's calls have no target.
static Result<void> RecordDeath(ue::Object /*world_context*/, ue::Object target) {
  if (!target) return {};
  ++deaths;
  const uint64_t tick = ue::TickCount();
  const int index = ue::ObjectIndex(target);
  const memory::Address address = target.Address();
  return ue::QueueOnGameThread("death: PlayerDied", [=](ue::GameThread game_thread) {
    EmitDeath(game_thread, tick, index, address);
    return ue::Step::kDone;
  });
}

using DeathHook =
    ue::NativeHook<decltype(DeathTypes::AIDataManager::on_player_death), &RecordDeath>;

ue::Declarations& DeathDeclarations() { return Types().group; }

Result<void> InstallDeathHooks(const gml::mod::Host& host) {
  const Result<memory::Address> hooked = DeathHook::Install(host, Types().manager.on_player_death);
  if (!hooked) return std::unexpected(hooked.error());
  host.Info("death: hooked AIDataManager:OnPlayerDeath's implementation at {:016X}", *hooked);
  return {};
}

void ForgetDeathHooks() { DeathHook::Forget(); }

DeathsSeen SeenDeaths() { return {.implementation = DeathHook::Target(), .deaths = deaths}; }

#ifdef CVAP_DEV
Result<void> KillPlayer(ue::GameThread game_thread) {
  const DeathTypes& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) return ready;
  if (const Result<void> offline = RequireOfflineField(game_thread); !offline) {
    return std::unexpected(offline.error());
  }
  const Result<Player> player = Player::Find(game_thread);
  if (!player) return std::unexpected(player.error());
  if (!*player) return Fail("no player character");

  if (!types.helper.try_execute_death.Call(game_thread, player->Character(),
                                           CharacterDownType::kNone, false, true)) {
    return Fail("the game declined to kill the player");
  }
  return {};
}
#endif

Result<void> CallDeathHookIdle(ue::GameThread game_thread, int calls) {
  const DeathTypes& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) return ready;
  for (int i = 0; i < calls; ++i) {
    types.manager.on_player_death.Call(game_thread, ue::Object(), ue::Object());
  }
  return {};
}

}  // namespace cvap::cv
