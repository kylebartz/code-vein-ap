// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/fake_runtime.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#include "doctest/doctest.h"
#include "gml/archipelago/items.h"
#include "gml/mod.h"

#include "ap/new_game.h"
#include "ap/save_binding.h"
#include "archipelago/tests/fake_server.h"
#include "base/error.h"
#include "cv/arena_gate.h"
#include "cv/bosses.h"
#include "cv/chests.h"
#include "cv/collected_triggers.h"
#include "cv/events.h"
#include "cv/fake_game_thread.h"
#include "cv/flow.h"
#include "cv/grants.h"
#include "cv/partner.h"
#include "cv/pickups.h"
#include "cv/save.h"
#include "cv/save_record.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap {

namespace fs = std::filesystem;
using aptest::game;

namespace cv {

Result<SaveRecord> ReadSaveRecord(ue::GameThread /*game_thread*/) {
  ++game->record_reads;
  return game->table;
}
Result<int32_t> CharacterSlot(ue::GameThread /*game_thread*/) {
  if (!game->slot_known) return Fail("injected slot lookup failure");
  return game->slot;
}
bool SaveHooksInstalled(ue::GameThread /*game_thread*/) { return true; }
uint64_t TakePublishedSaveAttempt(ue::GameThread /*game_thread*/) {
  return std::exchange(game->published_save_attempt, 0);
}
bool AtTitle(ue::GameThread /*game_thread*/) { return game->title; }
bool InField(ue::GameThread /*game_thread*/) { return game->field; }
Result<bool> InFieldNow(ue::GameThread game_thread) { return InField(game_thread); }
Result<bool> IsOffline(ue::GameThread /*game_thread*/) {
  if (!game->offline_known) return Fail("injected Offline lookup failure");
  return game->offline;
}
Result<void> RequireQuietSession(ue::GameThread /*game_thread*/) {
  if (!game->offline_known) return Fail("injected Offline lookup failure");
  if (!game->offline) return Fail("the game is in Online mode");
  if (game->session_busy) return Fail("injected busy session");
  return {};
}
Result<void> RequireOfflineFieldForEvidence(ue::GameThread game_thread) {
  if (!InField(game_thread)) return Fail("outside the Offline field");
  if (!game->offline_known) return Fail("injected Offline lookup failure");
  if (!game->offline) return Fail("the game is in Online mode");
  return {};
}
Result<void> RequireOfflineField(ue::GameThread game_thread) {
  if (!InField(game_thread)) return Fail("outside the Offline field");
  return RequireQuietSession(game_thread);
}
Result<void> InvalidateSaveRecord(ue::GameThread /*game_thread*/) {
  ++game->invalidations;
  if (game->fail_invalidation) return Fail("injected carrier invalidation failure");
  game->table[std::u16string(kSaveRecordLength)] = kInvalidatedSaveRecordLength;
  return {};
}
Result<void> WriteSaveRecord(ue::GameThread game_thread, const SaveRecord& record) {
  game->attempted_write = record;
  if (game->fail_write) {
    const auto invalidated = InvalidateSaveRecord(game_thread);
    if (!invalidated) return invalidated;
    return Fail("injected first carrier write failure");
  }
  game->table = record;
  if (game->fail_readback) return Fail("injected failure reading back the committed carrier");
  return {};
}
Result<bool> RequestCharacterSave(ue::GameThread game_thread, SaveRequest request) {
  ++game->replayed_saves;
  return ap::BeforeSave(game_thread, request).transform([](SavePreparation value) {
    return value.run;
  });
}

// Gives up to game->grant_limit of `count`; a failure or an unready game gives nothing.
Result<GrantResult> Give(ue::GameThread /*game_thread*/, std::string_view asset, int32_t count,
                         std::optional<int32_t> /*level*/) {
  if (!game->grant_ready) return Fail("injected unready game");
  ++game->grants;
  if (game->during_grant) game->during_grant();
  if (game->fail_grant) return Fail("injected grant failure");
  const int64_t added = std::min<int64_t>(count, game->grant_limit.value_or(count));
  game->inventory[std::string(asset)] += added;
  return GrantResult{.added = added, .stored = 0, .already_owned = false, .notice = {}};
}

Result<GrantResult> EnsureRegeneration(ue::GameThread /*game_thread*/, std::string_view asset,
                                       int32_t level) {
  if (!game->grant_ready) return Fail("injected unready game");
  ++game->grants;
  // The two factor articles from the census (research/regen.md).
  auto& current = asset.ends_with("_2") ? game->heal_level : game->usage_level;
  if (current >= level) {
    return GrantResult{.added = 0, .stored = 0, .already_owned = true, .notice = {}};
  }
  const int32_t added = level - std::exchange(current, level);
  return GrantResult{.added = added, .stored = 0, .already_owned = false, .notice = {}};
}

void SetGroundRules(ue::GameThread /*game_thread*/, std::span<const GroundRule> rules) {
  game->ground_rules.assign(rules.begin(), rules.end());
}

void SetChestRules(ue::GameThread /*game_thread*/, const ChestRules& rules) {
  game->chest_rules = rules;
}
void SetBossRule(ue::GameThread /*game_thread*/, std::optional<BossRule> rule) {
  game->boss_rule = rule;
}

Result<void> GrantReady(ue::GameThread /*game_thread*/) {
  if (!game->grant_ready) return Fail("injected unready game");
  return {};
}

Result<std::optional<PartnerReading>> ReadPartner(ue::GameThread /*game_thread*/) {
  return PartnerReading{.player = game->player,
                        .instance = game->partner_instance,
                        .buddy = game->buddy,
                        .underground = game->underground,
                        .lane_ended = game->lane_ended};
}

Result<void> ResetPartner(ue::GameThread /*game_thread*/, ue::Object player) {
  if (player != game->player) return Fail("reset on another player");
  game->buddy = kNoBuddy;
  ++game->partner_resets;
  return {};
}

Result<void> DestroyPartnerInstance(ue::GameThread /*game_thread*/, ue::Object player) {
  if (player != game->player) return Fail("destroy on another player");
  game->partner_instance = ue::Object();
  ++game->partner_destroys;
  return {};
}

Result<void> ShowPartnerNotice(ue::GameThread /*game_thread*/, std::u16string_view /*message*/) {
  ++game->partner_notices;
  if (game->fail_partner_notice) return Fail("popup refused");
  return {};
}

Result<void> ShowPickupLabel(ue::GameThread /*thread*/, std::u16string_view label) {
  game->pickup_labels.push_back(ue::ToUtf8(label));
  if (game->reject_pickup_label) return Fail("indicator refused label");
  return {};
}

Result<void> FieldNoticeReady(ue::GameThread /*game_thread*/) {
  if (!game->field || !game->indicator_ready) return Fail("injected unready HUD");
  return {};
}

Result<void> ShowFieldNotice(ue::GameThread /*game_thread*/, std::u16string_view message) {
  game->notices.push_back(ue::ToUtf8(message));
  return {};
}

Result<ArenaGate> SetArenaGate(ue::GameThread /*game_thread*/, const ArenaGateRule& rule,
                               bool closed) {
  if (rule.defeat_symbol != "Boss_St02") return Fail("gate for another arena");
  if (!closed) {
    if (std::exchange(game->arena_closed, false)) ++game->arena_opens;
    return ArenaGate::kOpen;
  }
  ++game->arena_attempts;
  if (game->arena != ArenaGate::kClosed) return game->arena;
  if (!std::exchange(game->arena_closed, true)) ++game->arena_closes;
  return ArenaGate::kClosed;
}

bool ArenaDenialPending() { return game != nullptr && game->arena_denied; }
void DropArenaDenial(ue::GameThread /*game_thread*/) {
  if (game != nullptr) game->arena_denied = false;
}
Result<bool> TakeArenaDenial(ue::GameThread /*game_thread*/) {
  if (game == nullptr || !std::exchange(game->arena_denied, false)) return false;
  if (game->arena_lookup_failed) return Fail("brush lookup failed");
  return game->arena_closed;
}

bool ArenaGateHeld() { return game != nullptr && game->arena_closed; }

void ReleaseArenaGate(ue::GameThread game_thread) {
  if (game != nullptr) {
    std::ignore = SetArenaGate(game_thread, {.package = "", .defeat_symbol = "Boss_St02"}, false);
  }
}

Result<CollectedTriggers> SetCollectedTriggers(ue::GameThread /*game_thread*/,
                                               std::span<const CollectedPlacement> collected) {
  ++game->trigger_attempts;
  const auto listed = [&](const std::string& actor) {
    return std::ranges::contains(collected, actor, &CollectedPlacement::actor);
  };
  game->triggers_shown += static_cast<int>(std::erase_if(
      game->hidden_triggers, [&](const std::string& actor) { return !listed(actor); }));
  for (const CollectedPlacement& placement : collected) {
    if (!std::ranges::contains(game->hidden_triggers, placement.actor)) {
      game->hidden_triggers.emplace_back(placement.actor);
    }
  }
  if (game->trigger_failure) return Fail(*game->trigger_failure);
  return game->triggers;
}

bool CollectedTriggersHeld() { return game != nullptr && !game->hidden_triggers.empty(); }

void ReleaseCollectedTriggers(ue::GameThread game_thread) {
  if (game != nullptr) std::ignore = SetCollectedTriggers(game_thread, {});
}

uint64_t PartnerChanges() { return game == nullptr ? 0 : game->partner_changes; }

}  // namespace cv

namespace aptest {

Game* game = nullptr;

RuntimeFixture::RuntimeFixture()
    : root(fs::temp_directory_path() /
           ("cvap-runtime-" + gml::archipelago::SaveBinding::Create().save_id)) {
  game = &fake_game;
  auto host = prior_host.Raw();
  host.ctx = &saved_state;
  host.state = [](void* ctx, const char* name, std::size_t size) -> void* {
    auto& bytes = (*static_cast<HostState*>(ctx))[name];
    if (bytes.empty()) bytes.resize(size);
    return bytes.size() == size ? bytes.data() : nullptr;
  };
  gml::mod::CurrentHost() = gml::mod::Host(host);
}

RuntimeFixture::~RuntimeFixture() {
  test::Jobs().clear();
  ap::Stop();
  gml::mod::CurrentHost() = prior_host;
  game = nullptr;
  std::error_code ignored;
  fs::remove_all(root, ignored);
}

void Tick() {
  test::OnGameThread(&ap::OnTick);
  test::RunJobs();
}

void Enter(ue::GameThread token, int32_t slot, cv::SaveRecord record) {
  game->slot = slot;
  game->table = std::move(record);
  game->field = true;
  game->title = false;
  cv::Emit(token, {.data = cv::SaveLoaded{.via = "ToFieldAsHost_FromTitle_ViaDecidedSavedataToLoad",
                                          .from_title = true}});
}

ap::BindRequest ConnectUnbound(const std::string& server) {
  Result<ap::BindRequest> request = Fail("not run");
  test::OnGameThread([&](ue::GameThread token) {
    const auto owner = ap::CurrentBindOwner(token);
    REQUIRE(owner.has_value());
    request =
        ap::RequestUnboundConnection(token, owner.value_or(ap::BindOwner{}), server, "Vein", "");
  });
  REQUIRE(request.has_value());
  return request.value_or(ap::BindRequest{});
}

ap::BindOffer AwaitOffer() {
  std::optional<ap::BindOffer> offer;
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    test::OnGameThread([&](ue::GameThread token) { offer = ap::PendingBindOffer(token); });
    return offer.has_value();
  }));
  return offer.value_or(ap::BindOffer{});
}

void ConsentTo(const std::string& server) {
  // A fresh load schedules attachment. Wait for the same form the player can actually open.
  REQUIRE(fake::WaitUntil([] {
    Tick();
    bool available = false;
    test::OnGameThread(
        [&](ue::GameThread token) { available = ap::CurrentBindOwner(token).has_value(); });
    return available;
  }));
  ConnectUnbound(server);
  const auto offer = AwaitOffer();
  test::OnGameThread(
      [&](ue::GameThread token) { REQUIRE(ap::ConfirmBindOffer(token, offer).has_value()); });
  REQUIRE(fake::WaitUntil([] {
    Tick();
    bool ready = false;
    test::OnGameThread([&](ue::GameThread token) { ready = ap::CharacterReady(token); });
    return ready;
  }));
}

}  // namespace aptest
}  // namespace cvap
