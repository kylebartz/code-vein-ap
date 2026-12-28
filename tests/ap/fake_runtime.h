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

#include "cv/pickups.h"
#include "cv/save_record.h"
#include "ue/game_thread.h"

namespace cvap::aptest {

using HostState = std::map<std::string, std::vector<std::byte>>;

struct Game {
  cv::SaveRecord table;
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
  bool fail_write = false;
  bool fail_readback = false;
  bool slot_known = true;
  // Grants: counts per asset, what the game accepts, and the Regeneration levels.
  std::map<std::string, int64_t, std::less<>> inventory;
  std::optional<int64_t> grant_limit;  // the most one grant adds
  bool grant_ready = true;
  bool fail_grant = false;
  int grants = 0;
  int32_t heal_level = 0;
  int32_t usage_level = 0;
  // Runs inside a grant, for game code that changes the attachment.
  std::function<void()> during_grant;
  // The ground rules the AP layer gave cv/ last.
  std::vector<cv::GroundRule> ground_rules;
  // The chest's rule the AP layer gave cv/ last.
  std::optional<cv::GroundRule> chest_rule;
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

}  // namespace cvap::aptest

#endif  // TESTS_AP_FAKE_RUNTIME_H_
