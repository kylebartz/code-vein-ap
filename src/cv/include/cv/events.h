// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// What the game layer saw the game do, as events (docs/scope.md, "The client mod": cv -> ap).
// cv/'s modules emit them on the game thread, from a queued job or from cv's every-tick function
// (the flow's events), never from a hook's observer (docs/standards/performance.md); the
// subscribers are the Archipelago client and dev/'s journal.
//
// An event is plain data copied out of the game, with no handles, so a subscriber may keep it.
#ifndef SRC_CV_INCLUDE_CV_EVENTS_H_
#define SRC_CV_INCLUDE_CV_EVENTS_H_

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "cv/flag_copy.h"
#include "cv/flow.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// The player character died: the game's death sequence decided it, as the death fade began
// (AIDataManager:OnPlayerDeath; research/engine.md, "Detecting the player's death"). Once per
// death.
struct PlayerDied {
  std::string character;  // the dying character's object name, e.g. BP_Player_C_0
  std::string level;      // the world its level belongs to, e.g. MainGame
};

// An item was given to a character: ItemComponent:RPCServer_GainItem, which a ground item's pickup
// calls (research/engine.md, "Hooking a member function"). Once per call that gives an article
// (a call with none, as the performance suite's, emits nothing); #7 ties it to the pickup.
struct ItemGained {
  std::string article;  // the article's object name, e.g. DA_Item_Expendables_NonEssential_9
  int32_t count = 0;
  std::string owner;  // the character whose item component it went to, e.g. BP_Player_C_0
};

// One repair reward at the restoration UI (research/restorations.md). The tick belongs to
// both the grant and the UI lookup. The memory fields preserve the lookup's result.
struct VestigeRestored {
  std::string article;
  std::string article_path;
  int32_t count = 0;
  std::string article_flag;
  std::string memory;
  std::string memory_row;
  std::string symbol;
  std::vector<FlagSet> flags;
};

// The result of a field pickup. The event tick is the gain tick when a gain was matched, or
// the hold write's tick otherwise. The game's pickup animation can finish several ticks later.
struct LocationTaken {
  std::string actor;
  std::string level;
  std::string package;
  std::string article;
  int32_t count = 0;
  std::string article_flag;
  std::string hold_name;
  std::optional<uint64_t> hold_tick;
  bool hold_persistent = false;
  std::optional<bool> hold_value;
  bool gained = false;
  std::vector<FlagSet> flags;  // changes observed on the gain tick
};

// A gain or a true hold write establishes the placement before its journal entry is complete.
// `persistent` says the hold write was the saved one that marks the placement taken.
struct PickupEvidence {
  std::string actor;
  std::string level;
  bool gained = false;
  bool held = false;
  bool persistent = false;
};

// The configured contents of an item chest (research/chests.md).
struct ChestContent {
  std::string article;
  int32_t count = 0;
  int32_t grind = 0;
};

// One completed player opening. The tick is the transition from Opening to Opened.
struct ChestOpened {
  std::string actor;
  std::string level;
  std::string package;
  std::string hold_name;
  std::optional<bool> hold_value;
  std::vector<ChestContent> contents;
  std::vector<FlagSet> flags;
  // The game's award of the contents was withheld (SetChestRules, kReplace).
  bool award_withheld = false;
};

struct BossReward {
  std::string article;
  int32_t count = 0;
  bool gain_only_once = false;
  std::string once_symbol;
};

struct BossCooperativeReward {
  std::string article;
  int32_t count = 0;
};

// A final-phase reward call. The four lists are the arena's configured rewards, including
// entries that the original may skip. Item gains and acquisition flags can share the observation
// tick. A defeat flag write can arrive later (research/bosses.md, "Live battles").
struct BossRewards {
  std::string actor;
  std::string level;
  std::string package;
  std::string area_id;
  std::string defeat_symbol;
  std::string append_defeat_symbol;
  int phase = 0;  // battle phase 1 or 2
  bool not_goal = false;
  bool last_boss = false;
  std::vector<BossReward> host;
  std::vector<BossReward> guest;
  std::vector<BossCooperativeReward> co_op_host;
  std::vector<BossCooperativeReward> co_op_guest;
  // The game's award of the host row was withheld (SetBossRule), in a call the arena itself
  // reported as its final phase.
  bool award_withheld = false;
};

struct ShopMaterial {
  std::string article;
  int64_t count = 0;
};

// A completed purchase and its authored shop key (research/shops.md).
struct ShopPurchase {
  std::string vendor;
  std::string slot;
  std::string article;
  int32_t count = 0;
  bool limited = false;
  int64_t haze = 0;
  int64_t trade_points = 0;
  std::vector<ShopMaterial> materials;
};

// Each kind of event; a module adds its own here.
// The flag journal's (cv/flag_copy.h, cv/flow.h): a flag that changed, the writes that changed
// nothing, and the loads that replace the table.
using EventData =
    std::variant<PlayerDied, ItemGained, VestigeRestored, LocationTaken, PickupEvidence,
                 ChestOpened, BossRewards, ShopPurchase, FlagSet, FlagWritesUnchanged, SaveLoaded,
                 SaveUnloaded, NewGame, NewGameSaved>;

struct Event {
  // ue::TickCount() when it was observed (the hook's call, the flow read, or the pass that found
  // it), not when it was delivered.
  uint64_t tick = 0;
  EventData data;
};

// A subscriber is called on the game thread for each event, in the order they were emitted.
using Subscriber = void (*)(ue::GameThread game_thread, const Event& event);

// From OnInit and OnShutdown (any thread): subscribing twice is once; unsubscribing one that isn't
// subscribed does nothing.
void Subscribe(Subscriber subscriber);
void Unsubscribe(Subscriber subscriber);

// For cv/'s modules: gives `event` to each subscriber, in the order they subscribed.
void Emit(ue::GameThread game_thread, const Event& event);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_EVENTS_H_
