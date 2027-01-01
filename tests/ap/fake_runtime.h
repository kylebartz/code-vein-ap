// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The game behind the AP runtime's tests: the character table, slot, field and grants the ap
// layer reads through cv/, with the host's reload state in memory.
#ifndef TESTS_AP_FAKE_RUNTIME_H_
#define TESTS_AP_FAKE_RUNTIME_H_

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "gml/mod.h"

#include "ap/new_game.h"
#include "ap/save_binding.h"
#include "cv/arena_gate.h"
#include "cv/bosses.h"
#include "cv/chests.h"
#include "cv/collected_triggers.h"
#include "cv/partner.h"
#include "cv/pickups.h"
#include "cv/save_record.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::aptest {

using HostState = std::map<std::string, std::vector<std::byte>>;

struct Game {
  cv::SaveRecord table;
  int record_reads = 0;
  cv::SaveRecord attempted_write;
  int32_t slot = 2;
  uint64_t published_save_attempt = 0;
  int invalidations = 0;
  int replayed_saves = 0;
  bool field = false;
  bool offline = true;
  bool offline_known = true;
  // A rescue signal, co-op or another player in the session (cv::RequireQuietSession).
  bool session_busy = false;
  bool title = false;
  bool fail_invalidation = false;
  bool fail_write = false;
  bool fail_readback = false;
  bool slot_known = true;
  // Grants: counts per asset, what the game accepts, and the Regeneration levels.
  std::map<std::string, int64_t, std::less<>> inventory;
  std::optional<int64_t> grant_limit;  // the most one grant adds
  bool grant_ready = true;
  bool indicator_ready = true;  // Independent of grant eligibility, as in the prologue.
  bool fail_grant = false;
  int grants = 0;
  int32_t heal_level = 0;
  int32_t usage_level = 0;
  // Runs inside a grant, for game code that changes the attachment.
  std::function<void()> during_grant;
  // The ground rules the AP layer gave cv/ last.
  std::vector<cv::GroundRule> ground_rules;
  // The chest's rule the AP layer gave cv/ last.
  cv::ChestRules chest_rules;
  // Oliver's reward rule the AP layer gave cv/ last.
  std::optional<cv::BossRule> boss_rule;
  // The partner (cv/partner.h): the player and its partner's actor as handles, the field and
  // e02100, what the mod did, and SetBuddy calls the hook counted.
  uint8_t buddy = cv::kNoBuddy;
  ue::Object player = ue::Object(0x7000);
  ue::Object partner_instance;
  std::optional<bool> underground = true;
  bool lane_ended = false;  // e02100
  uint64_t partner_changes = 0;
  int partner_resets = 0;
  int partner_destroys = 0;
  int partner_notices = 0;
  bool fail_partner_notice = false;  // ShowPartnerNotice fails after counting
  // The field notices the AP layer showed (cv::ShowFieldNotice), as UTF-8.
  std::vector<std::string> notices;
  std::vector<std::string> pickup_labels;
  bool reject_pickup_label = false;
  // Oliver's arena gate (cv/arena_gate.h): what the next close finds, whether it is closed, and
  // the calls that closed or opened it.
  cv::ArenaGate arena = cv::ArenaGate::kClosed;
  bool arena_denied = false;
  bool arena_lookup_failed = false;
  bool arena_closed = false;
  // The collected triggers (cv/collected_triggers.h): the actors hidden now, what the next attempt
  // finds, and how many attempts and shows there were.
  std::vector<std::string> hidden_triggers;
  cv::CollectedTriggers triggers = cv::CollectedTriggers::kSettled;
  std::optional<std::string> trigger_failure;  // what each attempt then fails with, after its work
  int trigger_attempts = 0;
  int triggers_shown = 0;
  int arena_attempts = 0;  // closes asked for, whatever they found
  int arena_closes = 0;
  int arena_opens = 0;
};

extern Game* game;

struct RuntimeFixture {
  RuntimeFixture();
  RuntimeFixture(const RuntimeFixture&) = delete;
  RuntimeFixture& operator=(const RuntimeFixture&) = delete;
  RuntimeFixture(RuntimeFixture&&) = delete;
  RuntimeFixture& operator=(RuntimeFixture&&) = delete;
  ~RuntimeFixture();

  mutable Game fake_game;
  const gml::mod::Host prior_host = gml::mod::CurrentHost();
  HostState saved_state;
  std::filesystem::path root;
};

void Tick();
void Enter(ue::GameThread token, int32_t slot, cv::SaveRecord record);

// The player's explicit request to connect the attached unbound character to `server` as Vein.
ap::BindRequest ConnectUnbound(const std::string& server);
// Waits, ticking, for the offer the consent prompt would show, and returns it.
ap::BindOffer AwaitOffer();
// Both: connect, wait for the offer and confirm it, then wait for the bound carrier.
void ConsentTo(const std::string& server);

}  // namespace cvap::aptest

#endif  // TESTS_AP_FAKE_RUNTIME_H_
