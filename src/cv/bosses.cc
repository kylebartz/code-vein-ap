// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/bosses.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"
#ifdef CVAP_DEV
#include "cv/approach.h"
#endif
#include "cv/events.h"
#include "cv/modules.h"
#include "cv/player.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/hook.h"
#include "ue/ue.h"

namespace cvap::cv {

// The arena's current phase is captured at the reward call (research/bosses.md).
enum class BossAreaPhase : uint8_t { kPrePhase1 = 0, kPhase1 = 1, kPrePhase2 = 2, kPhase2 = 3 };

}  // namespace cvap::cv

template <>
struct cvap::ue::GameEnum<cvap::cv::BossAreaPhase> {
  using Phase = cv::BossAreaPhase;
  static constexpr auto kName = "EBossAreaPhase";
  static constexpr std::array kValues = {ue::EnumValueName{Phase::kPrePhase1, "PrePhase1"},
                                         ue::EnumValueName{Phase::kPhase1, "Phase1"},
                                         ue::EnumValueName{Phase::kPrePhase2, "PrePhase2"},
                                         ue::EnumValueName{Phase::kPhase2, "Phase2"}};
};

namespace cvap::cv {

// The types used in StructRef have external names for reproducible release DLLs.
struct BossAreaReward : ue::Bind {
  static constexpr auto kName = "BossAreaReward";
  explicit BossAreaReward(ue::Declarations& group) : Bind(group, kName, Kind::kStruct) {}
  ue::Field<ue::Object> article{*this, "ItemArticle"};
  ue::Field<int32_t> count{*this, "ItemCount"};
  ue::Field<bool> gain_only_once{*this, "GainOnlyOnce"};
  ue::Field<ue::FString> once_symbol{*this, "SymbolForGainOnlyOnce"};
};

struct BossAreaCooperativePlayReward : ue::Bind {
  static constexpr auto kName = "BossAreaCooperativePlayReward";
  explicit BossAreaCooperativePlayReward(ue::Declarations& group)
      : Bind(group, kName, Kind::kStruct) {}
  ue::Field<ue::Object> article{*this, "RewardArticle"};
  ue::Field<int32_t> count{*this, "Count"};
};

namespace {

using Rewards = ue::TArray<ue::StructRef<BossAreaReward>>;
using CooperativeRewards = ue::TArray<ue::StructRef<BossAreaCooperativePlayReward>>;

struct BossTypes {
  ue::Declarations group{"bosses"};
  BossAreaReward reward{group};
  BossAreaCooperativePlayReward cooperative_reward{group};

  // See research/bosses.md for the reward layouts and final-phase comparison.
  struct BossAreaBase : ue::Bind {
    explicit BossAreaBase(ue::Declarations& group) : Bind(group, "BossAreaBase") {}
    ue::Field<BossAreaPhase> current_phase{*this, "CurrentPhase"};
    ue::Field<ue::FName> id{*this, "BossAreaId"};
    ue::Field<ue::FString> defeat_symbol{*this, "BossDefeatSymbol"};
    ue::Field<ue::FString> append_defeat_symbol{*this, "AppendBossDefeatSymbol"};
    ue::Field<bool> not_goal{*this, "bNotGoal"};
    ue::Field<bool> last_boss{*this, "bIsLastBoss"};
    ue::Field<Rewards> host{*this, "BossAreaRewards"};
    ue::Field<Rewards> guest{*this, "BossAreaRewardsToGuest"};
    ue::Field<CooperativeRewards> co_op_host{*this, "CooperativePlayRewardToHost"};
    ue::Field<CooperativeRewards> co_op_guest{*this, "CooperativePlayRewardToGuest"};
    ue::MemberFunction<bool()> is_last_phase{*this, "IsLastPhase", {}};
    ue::MemberFunction<void()> multicast_gain_rewards{*this, "MulticastGainRewards", {}};
    // Whether the arena's battle runs and whether its boss is down, for the arena gate and
    // `goto`'s arena guard (research/engine.md, "Positions and approach points").
    ue::Field<bool> active{*this, "bIsActiveBossArea"};
    ue::Field<bool> defeated{*this, "bIsBossDefeated"};
  } area{group};
};

BossTypes& Types() {
  static auto& types = *new BossTypes;
  return types;
}

// The trigger volume whose overlap activates an arena (#119's window A), for the arena gate: a
// group of its own, so that the rewards don't depend on it.
struct BossTriggerTypes {
  ue::Declarations group{"boss trigger"};
  struct BossAreaBase : ue::Bind {
    explicit BossAreaBase(ue::Declarations& group) : Bind(group, "BossAreaBase") {}
    ue::Field<ue::Object> trigger{*this, "AreaActivate"};
  } area{group};
};

BossTriggerTypes& Triggers() {
  static auto& types = *new BossTriggerTypes;
  return types;
}

std::vector<BossReward> ReadRewards(Rewards rows) {
  const BossAreaReward& fields = Types().reward;
  std::vector<BossReward> rewards;
  for (const auto row : rows) {
    rewards.push_back({.article = ue::ObjectName(fields.article.Read(row)),
                       .count = fields.count.Read(row),
                       .gain_only_once = fields.gain_only_once.Read(row),
                       .once_symbol = fields.once_symbol.Read(row).Text()});
  }
  return rewards;
}

std::vector<BossCooperativeReward> ReadCooperativeRewards(CooperativeRewards rows) {
  const BossAreaCooperativePlayReward& fields = Types().cooperative_reward;
  std::vector<BossCooperativeReward> rewards;
  for (const auto row : rows) {
    rewards.push_back(
        {.article = ue::ObjectName(fields.article.Read(row)), .count = fields.count.Read(row)});
  }
  return rewards;
}

struct RewardCall {
  uint64_t tick;
  int slot;
  memory::Address address;
  BossAreaPhase phase;
  // The rule's award was withheld inside this call, which IsLastPhase reported as final.
  bool award_withheld = false;
};

// The observer and the tick both run on the game thread. Each tick drains the small
// buffer into a job so a reward call does not allocate or acquire the queue's lock.
struct RewardCalls {
  std::array<RewardCall, 16> entries{};
  std::size_t size = 0;
  int dropped = 0;
};

constinit thread_local RewardCalls pending;

// Set by the AP layer on the game thread; read by the reward hook on it.
constinit std::optional<BossRule> rule;

// The rule's award while its arena's reward call runs: the one award the call's host list makes
// to the local player of the rule's article and count. In the game the tail helper awards each
// host row with one direct call to GetItemOrWeaponOrJinkaku's body, its target
// GameplayStatics:GetPlayerCharacter(area, 0) (research/bosses.md, "Oliver: the reward
// replacement"). Armed before the original, disarmed after it; the game thread's state.
struct ArmedReward {
  memory::Address area = 0;
  memory::Address recipient = 0;
  memory::Address article = 0;
  int32_t count = 0;
  RewardCall* call = nullptr;
};
constinit thread_local ArmedReward armed;

// The rule's arena in its final phase with exactly the rule's host row, and the local player its
// award goes to; nothing otherwise, and the call stays vanilla.
// std-exception: performance -- the award can be withheld only inside the native call, so its
// phase and recipient are read there: IsLastPhase on each reward call of the rule's arena with the
// rule's row, and Player::Find (the game instance and GetPlayerCharacter) only when that call is
// final. Measured in the game once, with Frida attached: 247 us, instrumented; its cost without
// Frida is unknown (research/bosses.md, #115).
std::optional<ArmedReward> RuledAward(ue::GameThread game_thread, ue::Object area) {
  if (!rule || AwardGuardTarget() == 0) return std::nullopt;
  const auto& types = Types();
  const auto& fields = types.area;
  if (!fields.defeat_symbol.Read(area).Is(rule->defeat_symbol)) return std::nullopt;
  const Rewards host = fields.host.Read(area);
  if (host.Num() != 1) return std::nullopt;
  const ue::Object article = types.reward.article.Read(host[0]);
  if (!article || ue::NameIs(ue::NameOf(article), rule->article) != true ||
      types.reward.count.Read(host[0]) != rule->count) {
    return std::nullopt;
  }
  // The award alone doesn't prove the final phase: bGetAchievementAtPhase1End also gives it.
  if (!fields.is_last_phase.Call(game_thread, area)) return std::nullopt;
  const Result<Player> player = Player::Find(game_thread);
  if (!player || !player->Character()) return std::nullopt;
  return ArmedReward{.area = area.Address(),
                     .recipient = player->Character().Address(),
                     .article = article.Address(),
                     .count = rule->count,
                     .call = &pending.entries.at(pending.size - 1)};
}
BossRewards ReadArea(ue::Object area, BossAreaPhase phase) {
  const auto& fields = Types().area;
  const ue::Object world = ue::Outer(ue::Outer(area));  // actor -> level -> world -> package
  return {.actor = ue::ObjectName(area),
          .level = ue::ObjectName(world),
          .package = ue::ObjectName(ue::Outer(world)),
          .area_id = fields.id.Read(area).Text(),
          .defeat_symbol = fields.defeat_symbol.Read(area).Text(),
          .append_defeat_symbol = fields.append_defeat_symbol.Read(area).Text(),
          .phase = phase == BossAreaPhase::kPhase1 ? 1 : 2,
          .not_goal = fields.not_goal.Read(area),
          .last_boss = fields.last_boss.Read(area),
          .host = ReadRewards(fields.host.Read(area)),
          .guest = ReadRewards(fields.guest.Read(area)),
          .co_op_host = ReadCooperativeRewards(fields.co_op_host.Read(area)),
          .co_op_guest = ReadCooperativeRewards(fields.co_op_guest.Read(area))};
}

}  // namespace

static void EmitRewards(ue::GameThread game_thread, RewardCall call) {
  const ue::Object area = ue::StillAt(game_thread, call.slot, ue::Object(call.address));
  if (!area) {
    gml::mod::CurrentHost().Error("bosses: the area was gone before its journal event");
    return;
  }

  // A withheld award's final phase was read in its call: a later phase change can't undo it.
  const auto& fields = Types().area;
  if (call.award_withheld || (fields.current_phase.Read(area) == call.phase &&
                              fields.is_last_phase.Call(game_thread, area))) {
    BossRewards rewards = ReadArea(area, call.phase);
    rewards.award_withheld = call.award_withheld;
    Emit(game_thread, {.tick = call.tick, .data = std::move(rewards)});
  }
}

// Before the original: records the call, and arms the rule's award for its duration. A call that
// can't be recorded is never armed, so no award is withheld without its evidence.
static void RecordRewardCall(ue::Object& area) {
  if (!ue::IsGameThread() || !area || area == Types().area.DefaultObject()) return;
  armed = {};
  if (pending.size == pending.entries.size()) {
    ++pending.dropped;
    return;
  }
  pending.entries.at(pending.size++) = {.tick = ue::TickCount(),
                                        .slot = ue::ObjectIndex(area),
                                        .address = area.Address(),
                                        .phase = Types().area.current_phase.Read(area)};
  const std::optional<ue::GameThread> game_thread = ue::GameThread::Current();
  if (!game_thread) return;
  if (const auto award = RuledAward(*game_thread, area)) armed = *award;
}

// The award guard already recorded the result, even if the original made a nested call.
static void EndRewardCall(ue::Object area) {
  if (ue::IsGameThread() && armed.area == area.Address()) armed = {};
}

void OnBossTick(ue::GameThread game_thread) {
  game_thread.Check();
  if (pending.dropped != 0) {
    gml::mod::CurrentHost().Error("bosses: dropped {} reward calls from one tick",
                                  std::exchange(pending.dropped, 0));
  }
  if (pending.size == 0) return;

  const auto calls = std::span(pending.entries).first(std::exchange(pending.size, 0));
  std::vector<RewardCall> batch(calls.begin(), calls.end());
  const auto queued = ue::QueueOnGameThread(
      "bosses: BossRewards",
      [batch = std::move(batch), next = std::size_t{0}](ue::GameThread thread) mutable {
        EmitRewards(thread, batch.at(next++));
        return next == batch.size() ? ue::Step::kDone : ue::Step::kMore;
      });
  if (!queued && std::ranges::any_of(calls, &RewardCall::award_withheld)) {
    // The queue is closing: an unload or a reload in this tick.
    gml::mod::CurrentHost().Error(
        "bosses: the queue closed before a withheld award's journal event");
  }
}

using RewardHook =
    ue::RewritingNativeHook<decltype(BossTypes::BossAreaBase::multicast_gain_rewards),
                            &RecordRewardCall, &EndRewardCall>;

bool AllowBossAward(ue::Object target, ue::Object article, int32_t count) noexcept {
  if (armed.call == nullptr || !ue::IsGameThread()) return true;
  if (target.Address() != armed.recipient || article.Address() != armed.article ||
      count != armed.count) {
    return true;
  }
  // Consume the match before calling back into the game. A reload can discard the
  // journal job, so let the weapon through unless the check has already been kept.
  RewardCall* call = std::exchange(armed, {}).call;
  const auto thread = ue::GameThread::Current();
  if (!thread || !rule || rule->keep_check == nullptr || !rule->keep_check(*thread)) return true;
  call->award_withheld = true;
  return false;
}

void SetBossRule(ue::GameThread game_thread, std::optional<BossRule> rule_now) {
  game_thread.Check();
  rule = rule_now;
}

ue::Declarations& BossDeclarations() { return Types().group; }

Result<void> InstallBossHooks(const gml::mod::Host& host) {
  const auto hooked = RewardHook::Install(host, Types().area.multicast_gain_rewards);
  if (!hooked) return std::unexpected(hooked.error());
  host.Info("bosses: hooked BossAreaBase:MulticastGainRewards's implementation at {:016X}",
            *hooked);
  if (AwardGuardTarget() == 0) {
    host.Error("bosses: no award guard, so no boss reward is replaced");
  }
  return {};
}

void ForgetBossHooks() { RewardHook::Forget(); }

bool IsBossArena(ue::Object actor, std::string_view defeat_symbol) {
  const auto& types = Types();
  return types.group.Ready() && types.area.Is(actor) &&
         types.area.defeat_symbol.Read(actor).Is(defeat_symbol);
}

ue::Declarations& BossTriggerDeclarations() { return Triggers().group; }

ue::Object BossArenaTrigger(ue::Object actor) {
  const auto& types = Triggers();
  if (!types.group.Ready() || !types.area.Is(actor)) return {};
  return types.area.trigger.Read(actor);
}

std::optional<bool> BossArenaIdle(ue::Object actor) {
  const auto& types = Types();
  if (!types.group.Ready() || !types.area.Is(actor)) return std::nullopt;
  return !types.area.active.Read(actor) && !types.area.defeated.Read(actor) &&
         types.area.current_phase.Read(actor) == BossAreaPhase::kPrePhase1;
}

memory::Address BossRewardImplementation() { return RewardHook::Target(); }

#ifdef CVAP_DEV
Result<int> CheckBossRewardDispatch(ue::GameThread game_thread) {
  const auto& types = Types();
  if (const auto ready = types.group.Ready(); !ready) return std::unexpected(ready.error());

  const auto& reward = types.area.multicast_gain_rewards;
  const auto target =
      ue::FindImplementation(reward.Get(), reward.FullName(), types.area.DefaultObject());
  if (!target) return std::unexpected(target.error());
  int checked = 0;
  Result<void> result;
  // An explicit suite walk; only the declarations walk the array during normal play.
  ue::ForEachObject(game_thread, [&](ue::Object object) {
    if (!types.area.Is(object) || ue::IsDefaultObject(object)) return true;
    const auto implementation = ue::FindImplementation(reward.Get(), reward.FullName(), object);
    if (!implementation) {
      result = Fail(std::format("{}: {}", ue::Path(object), implementation.error().message));
      return false;
    }
    if (*implementation != *target) {
      result = Fail(std::format("{} has a different reward dispatch", ue::Path(object)));
      return false;
    }
    ++checked;
    return true;
  });
  if (!result) return std::unexpected(result.error());
  return checked;
}

std::optional<ArenaReading> BossArenaReading(ue::GameThread /*game_thread*/, ue::Object actor) {
  const auto& types = Types();
  if (!types.group.Ready() || !types.area.Is(actor)) return std::nullopt;
  return ArenaReading{.active = types.area.active.Read(actor),
                      .defeated = types.area.defeated.Read(actor),
                      .phase = static_cast<uint8_t>(types.area.current_phase.Read(actor))};
}

Result<void> CallBossRewardIdle(ue::GameThread game_thread, int calls) {
  const auto& types = Types();
  if (const auto ready = types.group.Ready(); !ready) return ready;
  const ue::Object area = types.area.DefaultObject();
  if (!area) return Fail("no boss area default object");
  const auto before = RewardHook::ObserverTime().Peek().count;
  for (int i = 0; i < calls; ++i) types.area.multicast_gain_rewards.Call(game_thread, area);
  const auto seen = RewardHook::ObserverTime().Peek().count - before;
  if (std::cmp_not_equal(seen, calls)) return Fail("idle calls did not reach the reward hook");
  return {};
}
#endif

}  // namespace cvap::cv
