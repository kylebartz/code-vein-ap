// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/items.h"

#include <atomic>
#include <cstdint>
#include <expected>

#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"
#include "cv/events.h"
#include "cv/modules.h"
#include "cv/player.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/hook.h"
#include "ue/ue.h"

// static rather than an anonymous namespace where a lambda goes into std::function: its type name
// ends up in the DLL (README, "Releases").
namespace cvap::cv {

namespace {

// Made on first use and never destroyed (ue/declare.h).
struct ItemTypes {
  ue::Declarations group{"items"};

  // A server RPC: its thunk calls the virtual _Implementation, slot 0x480 on Steam 1.53.93354
  // (research/engine.md, "Hooking a member function").
  struct ItemComponent : ue::Bind {
    explicit ItemComponent(ue::Declarations& g) : Bind(g, "ItemComponent") {}
    ue::MemberFunction<void(ue::Object article, int32_t count)> rpc_server_gain_item{
        *this, "RPCServer_GainItem", {"ItemArticle", "ItemCount"}};
  } component{group};

  // For the idle calls: the player character's item component, found by its class. The only
  // field that holds one is BP_Player_C's Blueprint field Item (+0xDC0), none in HumanCommonBase
  // (the Dumper-7 SDK; research/engine.md, "Hooking a member function").
  struct Actor : ue::Bind {
    explicit Actor(ue::Declarations& g) : Bind(g, "Actor") {}
    ue::MemberFunction<ue::Object(ue::Class component_class)> get_component_by_class{
        *this, "GetComponentByClass", {"ComponentClass"}};
  } actor{group};
};

ItemTypes& Types() {
  static auto& types = *new ItemTypes;
  return types;
}

std::atomic<int> gains{0};

// An object kept by its slot for the job, found again there (ue::StillAt).
struct Kept {
  int index = 0;
  memory::Address address = 0;
};
Kept Keep(ue::Object object) {
  return {.index = ue::ObjectIndex(object), .address = object.Address()};
}

}  // namespace

// The job the hook queues, a tick or more later: the article and the component are found again,
// since either may be gone by then (the component goes with its character).
static void EmitGain(ue::GameThread game_thread, uint64_t tick, Kept component, Kept article,
                     int32_t count) {
  ItemGained gained{.article = {}, .count = count, .owner = {}};
  if (const ue::Object found =
          ue::StillAt(game_thread, article.index, ue::Object(article.address))) {
    gained.article = ue::ObjectName(found);
  }
  if (const ue::Object found =
          ue::StillAt(game_thread, component.index, ue::Object(component.address))) {
    gained.owner = ue::ObjectName(ue::Outer(found));  // the component's character
  }
  if (gained.article.empty() || gained.owner.empty()) {
    gml::mod::CurrentHost().Error(
        "items: the article or the component was gone before its job ran");
  }
  Emit(game_thread, {.tick = tick, .data = gained});
}

// The hook's observer, on the game thread: records and queues, nothing more
// (docs/standards/performance.md). The performance suite's calls have no article.
static Result<void> RecordGain(ue::Object component, ue::Object article, int32_t count) {
  if (!article) return {};
  ++gains;
  const uint64_t tick = ue::TickCount();
  const Kept kept_component = Keep(component);
  const Kept kept_article = Keep(article);
  return ue::QueueOnGameThread("items: ItemGained", [=](ue::GameThread game_thread) {
    EmitGain(game_thread, tick, kept_component, kept_article, count);
    return ue::Step::kDone;
  });
}

using ItemHook =
    ue::NativeHook<decltype(ItemTypes::ItemComponent::rpc_server_gain_item), &RecordGain>;

ue::Declarations& ItemDeclarations() { return Types().group; }

Result<void> InstallItemHooks(const gml::mod::Host& host) {
  const Result<memory::Address> hooked =
      ItemHook::Install(host, Types().component.rpc_server_gain_item);
  if (!hooked) return std::unexpected(hooked.error());
  host.Info("items: hooked ItemComponent:RPCServer_GainItem's implementation at {:016X}", *hooked);
  return {};
}

void ForgetItemHooks() { ItemHook::Forget(); }

GainsSeen SeenGains() { return {.implementation = ItemHook::Target(), .gains = gains}; }

Result<ue::Object> FindComponent(ue::GameThread game_thread, ue::Object actor,
                                 ue::Class component) {
  const ItemTypes& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) return std::unexpected(ready.error());
  if (!types.actor.Is(actor)) return Fail("no actor to find a component on");
  return types.actor.get_component_by_class.Call(game_thread, actor, component);
}

Result<void> CallItemHookIdle(ue::GameThread game_thread, int calls) {
  const ItemTypes& types = Types();
  if (const Result<void> ready = types.group.Ready(); !ready) return ready;
  const Result<Player> player = Player::Find(game_thread);
  if (!player) return std::unexpected(player.error());
  if (!*player) return Fail("no player character (load a save)");

  const ue::Class item_class(types.component.Type().Address());
  const Result<ue::Object> component = FindComponent(game_thread, player->Character(), item_class);
  if (!component) return std::unexpected(component.error());
  if (!types.component.Is(*component)) return Fail("the player character has no ItemComponent");
  for (int i = 0; i < calls; ++i) {
    types.component.rpc_server_gain_item.Call(game_thread, *component, ue::Object(), 0);
  }
  return {};
}

}  // namespace cvap::cv
