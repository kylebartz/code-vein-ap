// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/items.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"
#include "cv/events.h"
#include "cv/modules.h"
#include "cv/player.h"
#include "ue/containers.h"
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

  struct ArticleBase : ue::Bind {
    explicit ArticleBase(ue::Declarations& g) : Bind(g, "ArticleBase") {}
    ue::Field<ue::FString> flag{*this, "ArticleFlagSymbol"};
  } article{group};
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

struct Gain {
  uint64_t tick = 0;
  Kept component;
  Kept article;
  int32_t count = 0;
  PickupTarget pickup;
};

// The RPC runs on the game thread. Queue each tick's burst together, without allocating in
// its observer. There were no gain RPCs on load in the #7 run (research/pickups.md).
struct RecordedGains {
  std::array<Gain, 256> entries;
  std::size_t size = 0;
  int dropped = 0;
  int queued = 0;
};
RecordedGains recorded;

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
// (docs/standards/performance.md). The performance suite's calls have no article. A replaced
// ground award reaches the game with no article and count 0, as #110's probe gave it
// (research/pickups.md, "Award boundary"), and is no gain.
static void RecordGain(ue::Object& component, ue::Object& article, int32_t& count) {
  if (!article || !ue::IsGameThread()) return;
  if (WithholdPickupGain(component, article, count)) {
    article = ue::Object();
    count = 0;
    return;
  }
  ++gains;
  if (recorded.size == recorded.entries.size()) {
    ++recorded.dropped;
    return;
  }
  const uint64_t tick = ue::TickCount();
  recorded.entries.at(recorded.size++) = {
      .tick = tick,
      .component = Keep(component),
      .article = Keep(article),
      .count = count,
      .pickup = MatchPickupGain(component, article, count, tick)};
}

void OnItemTick(ue::GameThread game_thread) {
  game_thread.Check();
  if (recorded.dropped != 0) {
    gml::mod::CurrentHost().Error("items: dropped {} gains from one tick",
                                  std::exchange(recorded.dropped, 0));
  }
  if (recorded.size == 0) return;

  const auto entries = std::span(recorded.entries).first(recorded.size);
  std::vector<Gain> batch(entries.begin(), entries.end());
  recorded.size = 0;
  bool copied_pickup = false;
  for (Gain& gain : batch) {
    MatchRestorationGain(gain.tick, gain.article.address, gain.count);
    if (gain.pickup.address == 0) continue;
    KeepPickupFlags(gain.tick);
    // Input acts on one elected trigger. Save its identity before Finish can destroy it.
    // If a tick contains additional matches, their snapshots go through the budgeted queue.
    if (!copied_pickup) {
      CollectPickupGain(game_thread, gain.tick, std::exchange(gain.pickup, PickupTarget{}));
      copied_pickup = true;
    }
  }
  if (ue::QueueOnGameThread("items: ItemGained", [batch = std::move(batch), next = std::size_t{0}](
                                                     ue::GameThread thread) mutable {
        EvidenceStep step(recorded.queued);
        const Gain& gain = batch.at(next++);
        EmitGain(thread, gain.tick, gain.component, gain.article, gain.count);
        return step.Continue(next != batch.size());
      })) {
    ++recorded.queued;
  }  // else the queue is closing
}

bool ItemGainsPending(ue::GameThread game_thread) {
  game_thread.Check();
  return recorded.queued != 0;
}

using ItemHook =
    ue::RewritingNativeHook<decltype(ItemTypes::ItemComponent::rpc_server_gain_item), &RecordGain>;

ue::Declarations& ItemDeclarations() { return Types().group; }

std::string ArticleFlag(ue::GameThread game_thread, ue::Object article) {
  game_thread.Check();
  const auto& fields = Types().article;
  return Types().group.Ready() && fields.Is(article) ? fields.flag.Read(article).Text()
                                                     : std::string{};
}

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
