// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "doctest/doctest.h"
#include "gml/archipelago/check_log.h"
#include "gml/archipelago/client.h"
#include "gml/archipelago/items.h"

#include "ap/fake_runtime.h"
#include "ap/save_binding.h"
#include "archipelago/tests/fake_server.h"
#include "base/error.h"
#include "cv/events.h"
#include "cv/fake_game_thread.h"
#include "cv/flow.h"
#include "cv/save.h"
#include "cv/save_record.h"
#include "shared-data/shared_data.h"
#include "support/fake_host.h"
#include "ue/game_thread.h"

namespace cvap {
namespace {

namespace fs = std::filesystem;
namespace archipelago = gml::archipelago;
using aptest::Enter;
using aptest::game;
using aptest::RuntimeFixture;
using aptest::Tick;

void ServeRig(fake::Server& server) {
  server.WithRoom([](fake::Room& room) {
    room.seed = "CodeVeinDelivery";
    room.game = "Code Vein";
    room.slot_name = "Vein";
    room.players = {{1, "Vein"}};
    room.games = {{1, "Code Vein"}};
    room.locations[591001] = {.item = 100, .receiver = 1};
  });
}

std::vector<int64_t> SlotChecks(const fs::path& saves, const std::string& seed) {
  // The client appends acknowledgments on its I/O thread. Read a consistent snapshot
  // (CheckLog::Open rejects a file changed during the read). Never retry a missing check.
  const auto path = saves / "archipelago" / archipelago::CheckLog::SlotFileName(seed, 1);
  REQUIRE(fs::exists(path));
  archipelago::CheckLog log;
  using Open = archipelago::CheckLog::OpenResult;
  auto result = Open::kFailed;
  REQUIRE(fake::WaitUntil([&] {
    result = log.Open(path, {.seed = seed, .slot = 1, .slot_name = "Vein", .save_id = {}});
    return result != Open::kFailed || !log.Error().ends_with(" changed while it was being read");
  }));
  REQUIRE(result == Open::kOpened);
  return log.Checks();
}

}  // namespace

TEST_CASE("a first write retry keeps its ID and only a verified character reports the rig pickup") {
  const RuntimeFixture fixture;
  fake::Server server;
  ServeRig(server);
  const auto endpoint = server.Url();
  server.Stop();
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  {
    std::ofstream config(fixture.root / "archipelago.cfg");
    config << "server=" << endpoint << "\nslot=Vein\nchecks=delivery-rig\n";
    REQUIRE(config.good());
  }
  REQUIRE(ap::Start(saves));

  cv::SaveRecord persisted;
  test::OnGameThread([&](ue::GameThread token) {
    Enter(token, 2, {});
    Tick();
    CHECK_FALSE(ap::CharacterReady(token));

    game->field = false;
    cv::Emit(token, {.data = cv::NewGame{}});
    game->fail_write = true;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = 0, .async = true}).has_value());
    const auto first = game->attempted_write;
    REQUIRE_FALSE(first.empty());
    CHECK_FALSE(ap::BeforeSave(token, {.slot = 1, .async = true}).has_value());
    game->fail_write = false;
    const auto retry = ap::BeforeSave(token, {.slot = 0, .async = true});
    REQUIRE(retry);
    CHECK(retry->run);
    CHECK(game->table == first);
    persisted = game->table;
    game->slot = 0;
    game->field = true;
    Tick();
    CHECK_FALSE(ap::CharacterReady(token));

    cv::Emit(token, {.data = cv::PickupEvidence{.actor = "BP_FieldTriggerItem_Add4",
                                                .level = "St02_Underpass_GameBP",
                                                .held = true,
                                                .persistent = true}});
    game->published_save_attempt = retry->attempt;
    REQUIRE(game->published_save_attempt != 0);
    cv::Emit(token, {.data = cv::NewGameSaved{}});
    Tick();
    CHECK(ap::CharacterReady(token));
    game->offline = false;
    CHECK_FALSE(ap::CharacterReady(token));
    game->offline = true;
    CHECK(ap::CharacterReady(token));
    game->slot = 1;
    CHECK_FALSE(ap::CharacterReady(token));
    game->slot = 0;
    game->slot_known = false;
    CHECK_FALSE(ap::CharacterReady(token));
    game->slot_known = true;
    CHECK(ap::CharacterReady(token));
  });

  Tick();
  const auto encoded = cv::DecodeSaveRecord(0, persisted);
  REQUIRE(encoded);
  REQUIRE(*encoded);
  const auto id = archipelago::SaveBinding::Decode(**encoded);
  if (!id) {
    FAIL("the first native snapshot has no valid save ID");
    return;
  }
  archipelago::CheckLog log;
  CHECK(log.Open(saves / "archipelago" / archipelago::CheckLog::UnboundFileName(id->save_id),
                 {.seed = {}, .slot_name = {}, .save_id = id->save_id}) ==
        archipelago::CheckLog::OpenResult::kOpened);
  CHECK(log.Checks().empty());

  test::OnGameThread([&](ue::GameThread token) {
    game->field = false;
    game->title = true;
    cv::Emit(token,
             {.data = cv::SaveUnloaded{.via = "ToTitle_FromFieldAsHost_ViaQuitGameNormaly"}});
    Tick();
    Enter(token, 0, persisted);
    Tick();
    CHECK(ap::CharacterReady(token));
  });

  server.Start();
  CHECK_EQ(server.Count("Connect"), 0);
  aptest::ConsentTo(server.Url());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.WithRoom([](const fake::Room& room) { return room.checked.contains(591001); });
  }));
  CHECK_EQ(SlotChecks(saves, "CodeVeinDelivery"), std::vector<int64_t>{591001});
  const auto connects = server.Count("Connect");
  server.Drop();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > connects;
  }));

  test::OnGameThread([&](ue::GameThread token) {
    Enter(token, 2, {});
    Tick();
    CHECK_FALSE(ap::CharacterReady(token));
    CHECK(cv::RequestCharacterSave(token, {.slot = 2, .async = false}).value_or(false));
    CHECK(game->table.empty());

    game->field = false;
    cv::Emit(token, {.data = cv::NewGame{}});
    const auto earlier = ap::BeforeSave(token, {.slot = 1, .async = true});
    REQUIRE(earlier);
    REQUIRE(earlier->run);
    REQUIRE(earlier->attempt != 0);
    game->slot = 1;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = 2, .async = true}));
    const auto current = ap::BeforeSave(token, {.slot = -1, .async = true});
    REQUIRE(current);
    REQUIRE(current->run);
    REQUIRE(current->attempt != 0);
    CHECK(current->attempt != earlier->attempt);
    game->published_save_attempt = earlier->attempt;
    game->field = true;
    cv::Emit(token, {.data = cv::NewGameSaved{}});
    Tick();
    CHECK_FALSE(ap::CharacterReady(token));
  });
}

namespace {

// Add4 and UC4 (data/catalog.json) are the two placements used for provisional evidence.
// The fake server's default Connected omits the apworld's slot data.
constexpr std::string_view kSeed = "77777777777777777777";

void ServeGenerated(fake::Server& server) {
  server.WithRoom([](fake::Room& room) {
    room.seed = kSeed;
    room.game = "Code Vein";
    room.slot_name = "Vein";
    room.players = {{1, "Vein"}};
    room.games = {{1, "Code Vein"}};
    room.locations[611001] = {.item = 610000, .receiver = 1};
    room.locations[611000] = {.item = 610001, .receiver = 1};
  });
  const fake::json options = {{"slot_data_version", 1},
                              {"data_version", shared_data::kDataVersion},
                              {"goal", std::string(shared_data::kGoal)},
                              {"partner", "vanilla"},
                              {"features", {{"extra_pickups", false}, {"oliver_seal", false}}}};
  server.SetHook([options](fake::Conn& conn, const fake::json& command) {
    if (command.value("cmd", "") != "Connect") return false;
    const fake::json player = {
        {"team", 0}, {"slot", 1}, {"alias", "Vein"}, {"name", "Vein"}, {"class", "NetworkPlayer"}};
    const fake::json slot = {{"name", "Vein"},
                             {"game", "Code Vein"},
                             {"type", 1},
                             {"group_members", fake::json::array()},
                             {"class", "NetworkSlot"}};
    conn.Send(fake::json::array({{{"cmd", "Connected"},
                                  {"team", 0},
                                  {"slot", 1},
                                  {"players", {player}},
                                  {"missing_locations", {611000, 611001}},
                                  {"checked_locations", fake::json::array()},
                                  {"slot_data", options},
                                  {"slot_info", {{"1", slot}}},
                                  {"hint_points", 0}}}));
    return true;
  });
}

// Keep the server down until the character owns its first verified snapshot.
fs::path StartGenerated(const RuntimeFixture& fixture, fake::Server& server) {
  const auto endpoint = server.Url();
  server.Stop();
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  {
    std::ofstream config(fixture.root / "archipelago.cfg");
    config << "server=" << endpoint << "\nslot=Vein\n";
    REQUIRE(config.good());
  }
  REQUIRE(ap::Start(saves));
  return saves;
}

void TakeGround(ue::GameThread token, const char* actor) {
  cv::Emit(
      token,
      {.data = cv::PickupEvidence{
           .actor = actor, .level = "St02_Underpass_GameBP", .held = true, .persistent = true}});
}

// The new character's first save in `slot`.
cv::SaveRecord FirstSave(ue::GameThread token, int32_t slot) {
  game->slot = slot;
  const auto first = ap::BeforeSave(token, {.slot = slot, .async = true});
  REQUIRE(first);
  REQUIRE(first->run);
  const auto persisted = game->table;
  game->published_save_attempt = first->attempt;
  cv::Emit(token, {.data = cv::NewGameSaved{}});
  Tick();
  CHECK(ap::CharacterReady(token));
  return persisted;
}

// The pending evidence can reach the room only after the player confirms.
void ConfirmGenerated(const fs::path& saves, const cv::SaveRecord& record, fake::Server& server) {
  Tick();
  const auto encoded = cv::DecodeSaveRecord(0, record);
  REQUIRE(encoded);
  REQUIRE(*encoded);
  const auto id = archipelago::SaveBinding::Decode(**encoded);
  REQUIRE(id.has_value());
  const auto binding = id.value_or(archipelago::SaveBinding{});
  REQUIRE_FALSE(binding.Bound());
  archipelago::CheckLog log;
  REQUIRE(log.Open(saves / "archipelago" / archipelago::CheckLog::UnboundFileName(binding.save_id),
                   {.seed = {}, .slot_name = {}, .save_id = binding.save_id}) ==
          archipelago::CheckLog::OpenResult::kOpened);
  CHECK(log.Checks().empty());
  CHECK_FALSE(log.HasGoal());
  CHECK_EQ(game->grants, 0);
  ServeGenerated(server);
  server.Start();
  aptest::ConsentTo(server.Url());
}

std::set<int64_t> GeneratedChecks(const fs::path& saves) {
  Tick();
  const auto checks = SlotChecks(saves, std::string(kSeed));
  return {checks.begin(), checks.end()};
}

void StartNewCharacter(ue::GameThread token) {
  Enter(token, 2, {});
  Tick();
  game->field = false;
  cv::Emit(token, {.data = cv::NewGame{}});
  game->field = true;
}

}  // namespace

TEST_CASE("a new character keeps a placement taken while its slot was unknown") {
  const RuntimeFixture fixture;
  fake::Server server;
  const auto saves = StartGenerated(fixture, server);
  cv::SaveRecord saved;
  test::OnGameThread([&](ue::GameThread token) {
    StartNewCharacter(token);
    // Add4 while the slot lookup fails, then UC4 once it reads, both before the first save.
    game->slot_known = false;
    TakeGround(token, "BP_FieldTriggerItem_Add4");
    game->slot_known = true;
    game->slot = 0;
    TakeGround(token, "FieldTrigger_Item_UC4");
    saved = FirstSave(token, 0);
  });
  ConfirmGenerated(saves, saved, server);
  CHECK_EQ(GeneratedChecks(saves), std::set<int64_t>{611000, 611001});
}

TEST_CASE("a pickup taken in a busy session keeps its evidence and is reported once quiet") {
  const RuntimeFixture fixture;
  fake::Server server;
  const auto saves = StartGenerated(fixture, server);
  cv::SaveRecord saved;
  test::OnGameThread([&](ue::GameThread token) {
    StartNewCharacter(token);
    game->slot = 0;
    // Before the first save, with the slot known: the evidence the early recovery keeps.
    game->session_busy = true;
    TakeGround(token, "BP_FieldTriggerItem_Add4");
    game->session_busy = false;
    saved = FirstSave(token, 0);
  });
  ConfirmGenerated(saves, saved, server);
  CHECK_EQ(GeneratedChecks(saves), std::set<int64_t>{611000});

  // Attached: the game gave UC4 already, so its evidence stays while the report waits.
  test::OnGameThread([](ue::GameThread token) {
    game->session_busy = true;
    TakeGround(token, "FieldTrigger_Item_UC4");
  });
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(GeneratedChecks(saves), std::set<int64_t>{611000});
  game->session_busy = false;
  CHECK_EQ(GeneratedChecks(saves), std::set<int64_t>{611000, 611001});
}

TEST_CASE("pending pickups stay in the version 2 byte that older builds share across reloads") {
  RuntimeFixture fixture;
  fake::Server server;
  const auto saves = StartGenerated(fixture, server);
  auto bound = archipelago::SaveBinding::Create();
  bound.seed = kSeed;
  bound.slot = 1;
  bound.slot_name = "Vein";
  const auto saved = cv::EncodeSaveRecord(0, bound.Encode());
  REQUIRE(saved);
  test::OnGameThread([&](ue::GameThread token) {
    Enter(token, 0, *saved);
    Tick();
    REQUIRE(ap::CharacterReady(token));
    game->session_busy = true;
    TakeGround(token, "FieldTrigger_Item_UC4");
  });
  for (int tick = 0; tick < 5; ++tick) Tick();
  // The host block older builds read: one byte, UC4's bit 1 (ap/generated.h).
  const auto entry = std::ranges::find_if(fixture.saved_state, [](const auto& block) {
    return block.first.starts_with("cvap.generated-pickup.binding.v2.");
  });
  REQUIRE(entry != fixture.saved_state.end());
  const std::string key = entry->first;
  CHECK_EQ(entry->second, std::vector{std::byte{0x02}});

  // Each reload leaves the character and comes back to it with the byte as another build left it.
  const auto reload = [&](std::byte pending) {
    test::OnGameThread([](ue::GameThread token) {
      game->field = false;
      cv::Emit(token, {.data = cv::SaveUnloaded{}});
    });
    Tick();
    test::Jobs().clear();
    ap::Stop();
    fixture.saved_state[key] = {pending};
    REQUIRE(ap::Start(saves));
    test::OnGameThread([&](ue::GameThread token) { Enter(token, 0, *saved); });
    for (int tick = 0; tick < 5; ++tick) Tick();
  };
  // An older build cleared UC4: it doesn't come back.
  reload(std::byte{0x00});
  game->session_busy = false;
  CHECK_EQ(GeneratedChecks(saves), std::set<int64_t>{});
  // An older build kept UC4 pending: it isn't lost.
  game->session_busy = true;
  reload(std::byte{0x02});
  game->session_busy = false;
  CHECK_EQ(GeneratedChecks(saves), std::set<int64_t>{611001});
}

TEST_CASE("a new character's slot change leaves the earlier slot's placement behind") {
  const RuntimeFixture fixture;
  fake::Server server;
  const auto saves = StartGenerated(fixture, server);
  cv::SaveRecord saved;
  test::OnGameThread([&](ue::GameThread token) {
    StartNewCharacter(token);
    // Add4 under slot 1, then UC4 while the slot is unknown; the character is saved in slot 0.
    game->slot = 1;
    TakeGround(token, "BP_FieldTriggerItem_Add4");
    game->slot_known = false;
    TakeGround(token, "FieldTrigger_Item_UC4");
    game->slot_known = true;
    saved = FirstSave(token, 0);
  });
  ConfirmGenerated(saves, saved, server);
  CHECK_EQ(GeneratedChecks(saves), std::set<int64_t>{611001});
}

TEST_CASE("a refused slot drops what was taken while the slot was unknown") {
  const RuntimeFixture fixture;
  fake::Server server;
  const auto saves = StartGenerated(fixture, server);
  cv::SaveRecord saved;
  test::OnGameThread([&](ue::GameThread token) {
    StartNewCharacter(token);
    // A failed first write keeps the new character's identity in slot 0.
    game->fail_write = true;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = 0, .async = true}).has_value());
    game->fail_write = false;
    // Add4 while the slot is unknown, then a pickup under slot 1, which isn't this character's.
    game->slot_known = false;
    TakeGround(token, "BP_FieldTriggerItem_Add4");
    game->slot_known = true;
    game->slot = 1;
    TakeGround(token, "FieldTrigger_Item_UC4");
    // The new character's own UC4.
    game->slot = 0;
    TakeGround(token, "FieldTrigger_Item_UC4");
    saved = FirstSave(token, 0);
  });
  ConfirmGenerated(saves, saved, server);
  CHECK_EQ(GeneratedChecks(saves), std::set<int64_t>{611001});
}

TEST_CASE("a prior carrier cannot attach or collect a pickup during new character creation") {
  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  {
    std::ofstream config(fixture.root / "archipelago.cfg");
    config << "server=ws://127.0.0.1:1\nslot=Vein\nchecks=delivery-rig\n";
    REQUIRE(config.good());
  }
  const auto prior = archipelago::SaveBinding::Create();
  const auto carrier = cv::EncodeSaveRecord(0, prior.Encode());
  REQUIRE(carrier);
  REQUIRE(ap::Start(saves));

  test::OnGameThread([&](ue::GameThread token) {
    Enter(token, 0, *carrier);
    Tick();
    REQUIRE(ap::CharacterReady(token));
    game->field = false;
    cv::Emit(token, {.data = cv::SaveUnloaded{}});
    Tick();

    game->table.clear();
    cv::Emit(token, {.data = cv::NewGame{}});
    const auto first = ap::BeforeSave(token, {.slot = 0, .async = true});
    REQUIRE(first);
    REQUIRE(first->attempt != 0);
    REQUIRE(game->table != *carrier);
    game->published_save_attempt = first->attempt;
    game->table = *carrier;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = -1, .async = true}));
    CHECK_FALSE(ap::BeforeSave(token, {.slot = 0, .async = true}));
    CHECK(game->table == *carrier);
    game->field = true;
    cv::Emit(token, {.data = cv::NewGameSaved{}});
    Tick();
    CHECK_FALSE(ap::CharacterReady(token));

    cv::Emit(token, {.data = cv::PickupEvidence{.actor = "BP_FieldTriggerItem_Add4",
                                                .level = "St02_Underpass_GameBP",
                                                .held = true,
                                                .persistent = true}});
    Tick();
    test::Jobs().clear();
    ap::Stop();
    REQUIRE(ap::Start(saves));
    CHECK_FALSE(ap::BeforeSave(token, {.slot = -1, .async = true}));
    game->table.clear();
    CHECK(cv::RequestCharacterSave(token, {.slot = -1, .async = true}).value_or(false));
    game->table = *carrier;
    Tick();
    CHECK_FALSE(ap::CharacterReady(token));
    cv::Emit(token, {.data = cv::PickupEvidence{.actor = "BP_FieldTriggerItem_Add4",
                                                .level = "St02_Underpass_GameBP",
                                                .held = true,
                                                .persistent = true}});
    Tick();

    game->field = false;
    cv::Emit(token, {.data = cv::SaveUnloaded{}});
    Tick();
    Enter(token, 0, *carrier);
    Tick();
    REQUIRE(ap::CharacterReady(token));
    CHECK(cv::RequestCharacterSave(token, {.slot = -1, .async = true}).value_or(false));
    Tick();

    game->field = false;
    game->table.clear();
    cv::Emit(token, {.data = cv::NewGame{}});
    const auto valid = ap::BeforeSave(token, {.slot = 1, .async = true});
    REQUIRE(valid);
    REQUIRE(valid->attempt != 0);
    game->slot = 1;
    game->published_save_attempt = valid->attempt;
    game->field = true;
    cv::Emit(token, {.data = cv::NewGameSaved{}});
    Tick();
    CHECK(ap::CharacterReady(token));
    test::Jobs().clear();
    ap::Stop();
    REQUIRE(ap::Start(saves));
    Tick();
    CHECK(ap::CharacterReady(token));
  });

  archipelago::CheckLog log;
  CHECK(log.Open(saves / "archipelago" / archipelago::CheckLog::UnboundFileName(prior.save_id),
                 {.seed = {}, .slot_name = {}, .save_id = prior.save_id}) ==
        archipelago::CheckLog::OpenResult::kOpened);
  CHECK_FALSE(log.HasCheck(591001));
}

TEST_CASE("an interrupted first save retains its identity for native retries") {
  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  REQUIRE(ap::Start(saves));
  const auto prior = cv::EncodeSaveRecord(0, archipelago::SaveBinding::Create().Encode());
  REQUIRE(prior);

  test::OnGameThread([&](ue::GameThread token) {
    game->slot = 0;
    cv::Emit(token, {.data = cv::NewGame{}});
    const auto first = ap::BeforeSave(token, {.slot = -1, .async = true});
    REQUIRE(first);
    REQUIRE(first->attempt != 0);
    const auto prepared = game->table;
    const auto encoded = cv::DecodeSaveRecord(0, prepared);
    REQUIRE(encoded);
    REQUIRE(*encoded);
    const auto wrong_slot = cv::EncodeSaveRecord(1, **encoded);
    REQUIRE(wrong_slot);

    game->published_save_attempt = first->attempt;
    game->table.clear();
    const auto sync = ap::BeforeSave(token, {.slot = -1, .async = false});
    REQUIRE(sync);
    CHECK(sync->run);
    CHECK_EQ(sync->attempt, 0U);
    CHECK_EQ(game->table, prepared);

    // The native writer did not succeed, so the game is still waiting in creation.
    game->table = prepared;
    test::Jobs().clear();
    ap::Stop();
    REQUIRE(ap::Start(saves));
    // The new flow watcher first observes AvatarCreation in this interrupted transition.
    cv::Emit(token, {.data = cv::NewGame{}});
    game->table = *prior;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = -1, .async = true}));
    game->slot = 1;
    game->table = *wrong_slot;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = 1, .async = true}));

    game->slot = 0;
    game->table = prepared;
    REQUIRE(cv::InvalidateSaveRecord(token));
    CHECK_FALSE(ap::BeforeSave(token, {.slot = -1, .async = true}));
    game->table = prepared;
    game->offline = false;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = -1, .async = true}));
    CHECK_FALSE(ap::BeforeSave(token, {.slot = 0, .async = true}));
    game->offline_known = false;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = -1, .async = true}));
    CHECK_FALSE(ap::BeforeSave(token, {.slot = 0, .async = true}));
    game->offline_known = true;
    game->offline = true;
    const auto retry = ap::BeforeSave(token, {.slot = -1, .async = true});
    CHECK(retry.has_value());
    if (retry) {
      CHECK(retry->run);
      CHECK_EQ(retry->attempt, 0U);
    }
    CHECK(cv::RequestCharacterSave(token, {.slot = 0, .async = true}).value_or(false));
    CHECK_EQ(game->table, prepared);

    game->field = true;
    cv::Emit(token, {.data = cv::NewGameSaved{}});
    Tick();
    CHECK_FALSE(ap::CharacterReady(token));
    Enter(token, 0, prepared);
    Tick();
    CHECK(ap::CharacterReady(token));
  });
}

TEST_CASE("reload before first preparation resumes confirmed Offline creation") {
  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  REQUIRE(ap::Start(saves));

  test::OnGameThread([&](ue::GameThread token) {
    cv::Emit(token, {.data = cv::NewGame{}});
    ap::Stop();
    REQUIRE(ap::Start(saves));
    SUBCASE("Offline confirmed at first observation") {}
    SUBCASE("Offline becomes known before native capture") { game->offline_known = false; }
    cv::Emit(token, {.data = cv::NewGame{}});
    if (!game->offline_known) {
      CHECK_FALSE(ap::BeforeSave(token, {.slot = -1, .async = true}));
      CHECK(game->table.empty());
      game->offline_known = true;
    }
    const auto first = ap::BeforeSave(token, {.slot = -1, .async = true});
    REQUIRE(first);
    CHECK(first->run);
    CHECK_NE(first->attempt, 0U);
    const auto encoded = cv::DecodeSaveRecord(game->slot, game->table);
    REQUIRE(encoded);
    REQUIRE(*encoded);
    CHECK(archipelago::SaveBinding::Decode(**encoded).has_value());
    game->published_save_attempt = first->attempt;
    game->field = true;
    cv::Emit(token, {.data = cv::NewGameSaved{}});
    Tick();
    CHECK(ap::CharacterReady(token));
  });
}

TEST_CASE("reload during the initial carrier write permits only its native retry") {
  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  REQUIRE(ap::Start(saves));

  test::OnGameThread([&](ue::GameThread token) {
    constexpr int32_t kSlot = 0;
    int32_t request_slot = -1;
    SUBCASE("implicit retry with the target active") { game->slot = kSlot; }
    SUBCASE("explicit retry before the native writer selects the target") { request_slot = kSlot; }

    cv::Emit(token, {.data = cv::NewGame{}});
    game->fail_write = true;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = request_slot, .async = true}));
    const auto first = game->attempted_write;
    const auto invalid = game->table;
    REQUIRE(cv::IsInvalidatedSaveRecord(invalid));
    ap::Stop();
    REQUIRE(ap::Start(saves));
    cv::Emit(token, {.data = cv::NewGame{}});
    game->fail_write = false;

    CHECK_FALSE(ap::BeforeSave(token, {.slot = 1, .async = true}));
    const auto active = std::exchange(game->slot, 1);
    CHECK_FALSE(ap::BeforeSave(token, {.slot = -1, .async = true}));
    game->slot = active;
    game->offline = false;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = request_slot, .async = true}));
    game->offline = true;
    const auto foreign = cv::EncodeSaveRecord(kSlot, archipelago::SaveBinding::Create().Encode());
    REQUIRE(foreign);
    game->table = *foreign;
    REQUIRE(cv::InvalidateSaveRecord(token));
    CHECK_FALSE(ap::BeforeSave(token, {.slot = request_slot, .async = true}));
    game->table = invalid;
    const auto retry = ap::BeforeSave(token, {.slot = request_slot, .async = true});
    REQUIRE(retry);
    CHECK(retry->run);
    CHECK_EQ(retry->attempt, 0U);
    CHECK_EQ(game->table, first);

    game->slot = kSlot;
    ap::Stop();
    REQUIRE(ap::Start(saves));
    cv::Emit(token, {.data = cv::NewGame{}});
    const auto prepared = ap::BeforeSave(token, {.slot = -1, .async = true});
    REQUIRE(prepared);
    CHECK(prepared->run);
    CHECK_EQ(prepared->attempt, 0U);
    CHECK_EQ(game->table, first);
    game->field = true;
    cv::Emit(token, {.data = cv::NewGameSaved{}});
    Tick();
    CHECK_FALSE(ap::CharacterReady(token));
    Enter(token, kSlot, first);
    Tick();
    CHECK(ap::CharacterReady(token));
  });
}

TEST_CASE("an invalidated first write can retry only in confirmed Offline mode") {
  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  REQUIRE(ap::Start(saves));

  test::OnGameThread([&](ue::GameThread token) {
    int32_t request_slot = -1;
    SUBCASE("implicit slot") {}
    SUBCASE("explicit slot") { request_slot = 0; }
    cv::Emit(token, {.data = cv::NewGame{}});
    game->fail_write = true;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = request_slot, .async = true}));
    const auto first = game->attempted_write;
    const auto invalid = game->table;
    REQUIRE(cv::IsInvalidatedSaveRecord(invalid));

    game->fail_write = false;
    game->offline = false;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = request_slot, .async = true}));
    CHECK_EQ(game->table, invalid);
    game->offline_known = false;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = request_slot, .async = true}));
    CHECK_EQ(game->table, invalid);
    game->offline_known = true;
    game->offline = true;
    const auto retry = ap::BeforeSave(token, {.slot = request_slot, .async = true});
    REQUIRE(retry);
    CHECK(retry->run);
    CHECK_NE(retry->attempt, 0U);
    CHECK_EQ(game->table, first);
  });
}

TEST_CASE("reload cannot turn a generic invalidation into a first binding") {
  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  REQUIRE(ap::Start(saves));

  test::OnGameThread([&](ue::GameThread token) {
    cv::Emit(token, {.data = cv::NewGame{}});
    REQUIRE(cv::InvalidateSaveRecord(token));
    ap::Stop();
    REQUIRE(ap::Start(saves));
    cv::Emit(token, {.data = cv::NewGame{}});
    CHECK_FALSE(ap::BeforeSave(token, {.slot = -1, .async = true}));
    CHECK(game->attempted_write.empty());
  });
}

TEST_CASE("a pending prepared character keeps only the matching Offline pickup until title load") {
  const RuntimeFixture fixture;
  fake::Server server;
  ServeRig(server);
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  {
    std::ofstream config(fixture.root / "archipelago.cfg");
    config << "server=" << server.Url() << "\nslot=Vein\nchecks=delivery-rig\n";
    REQUIRE(config.good());
  }
  REQUIRE(ap::Start(saves));
  const auto foreign_binding = archipelago::SaveBinding::Create();
  constexpr int32_t kSlot = 2;
  const auto foreign = cv::EncodeSaveRecord(kSlot, foreign_binding.Encode());
  REQUIRE(foreign);

  test::OnGameThread([&](ue::GameThread token) {
    cv::Emit(token, {.data = cv::NewGame{}});
    const auto first = ap::BeforeSave(token, {.slot = -1, .async = true});
    REQUIRE(first);
    REQUIRE(first->attempt != 0);
    const auto prepared = game->table;
    const auto encoded = cv::DecodeSaveRecord(kSlot, prepared);
    REQUIRE(encoded);
    REQUIRE(*encoded);
    const auto binding = archipelago::SaveBinding::Decode(**encoded);
    REQUIRE(binding);
    const auto log_path =
        saves / "archipelago" / archipelago::CheckLog::UnboundFileName(binding->save_id);
    const auto foreign_path =
        saves / "archipelago" / archipelago::CheckLog::UnboundFileName(foreign_binding.save_id);

    bool interrupted = false;
    int32_t pickup_slot = kSlot;
    bool field_pickup = true;
    bool offline_pickup = true;
    bool foreign_pickup = false;
    const auto choose_pickup = [&] {
      SUBCASE("matching live slot and prepared ID") {}
      SUBCASE("foreign carrier") { foreign_pickup = true; }
      SUBCASE("wrong live slot") { pickup_slot = 1; }
      SUBCASE("Online pickup") { offline_pickup = false; }
      SUBCASE("pickup outside the settled field") { field_pickup = false; }
    };
    SUBCASE("after Stop and Start") {
      interrupted = true;
      choose_pickup();
    }
    SUBCASE("without a reload") { choose_pickup(); }
    if (interrupted) {
      ap::Stop();
      REQUIRE(ap::Start(saves));
    }
    game->field = true;
    Tick();
    CHECK_FALSE(ap::CharacterReady(token));
    game->table = foreign_pickup ? *foreign : prepared;
    game->slot = pickup_slot;
    game->field = field_pickup;
    game->offline = offline_pickup;
    const cv::PickupEvidence pickup{.actor = "BP_FieldTriggerItem_Add4",
                                    .level = "St02_Underpass_GameBP",
                                    .held = true,
                                    .persistent = true};
    cv::Emit(token, {.data = pickup});
    cv::Emit(token, {.data = pickup});
    Tick();
    CHECK_FALSE(fs::exists(log_path));
    CHECK_FALSE(fs::exists(foreign_path));
    CHECK_FALSE(ap::CharacterReady(token));

    game->offline = true;
    Enter(token, kSlot, prepared);
    Tick();
    REQUIRE(ap::CharacterReady(token));
    Tick();
    archipelago::CheckLog log;
    CHECK(log.Open(log_path, {.seed = {}, .slot_name = {}, .save_id = binding->save_id}) ==
          archipelago::CheckLog::OpenResult::kOpened);
    const bool recovered =
        pickup_slot == kSlot && field_pickup && offline_pickup && !foreign_pickup;
    const std::vector<int64_t> expected =
        recovered ? std::vector<int64_t>{591001} : std::vector<int64_t>{};
    CHECK(log.Checks().empty());
    CHECK_EQ(server.Count("Connect"), 0);
    aptest::ConsentTo(server.Url());
    Tick();
    CHECK_EQ(SlotChecks(saves, "CodeVeinDelivery"), expected);

    Enter(token, kSlot, *foreign);
    Tick();
    Tick();
    archipelago::CheckLog prior;
    CHECK(prior.Open(foreign_path,
                     {.seed = {}, .slot_name = {}, .save_id = foreign_binding.save_id}) ==
          archipelago::CheckLog::OpenResult::kOpened);
    CHECK(prior.Checks().empty());
  });
}

TEST_CASE("a wrong-slot field observation leaves the prepared creation retry intact") {
  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  REQUIRE(ap::Start(saves));

  test::OnGameThread([&](ue::GameThread token) {
    cv::Emit(token, {.data = cv::NewGame{}});
    const auto first = ap::BeforeSave(token, {.slot = -1, .async = true});
    REQUIRE(first);
    REQUIRE(first->attempt != 0);
    const auto original = game->table;
    game->slot = 1;
    game->field = true;
    Tick();
    CHECK_FALSE(ap::CharacterReady(token));
    CHECK_FALSE(ap::BeforeSave(token, {.slot = -1, .async = true}));
    bool resumed = false;
    SUBCASE("retry without reload") {}
    SUBCASE("retry after Stop and Start") {
      ap::Stop();
      REQUIRE(ap::Start(saves));
      Tick();
      resumed = true;
    }
    game->slot = 2;
    const auto retry = ap::BeforeSave(token, {.slot = -1, .async = true});
    REQUIRE(retry);
    CHECK(retry->run);
    CHECK_EQ(retry->attempt == 0U, resumed);
    CHECK_EQ(game->table, original);
    game->published_save_attempt = retry->attempt;
    cv::Emit(token, {.data = cv::NewGameSaved{}});
    Tick();
    CHECK_EQ(ap::CharacterReady(token), !resumed);
    Enter(token, game->slot, original);
    Tick();
    CHECK(ap::CharacterReady(token));
  });
}

TEST_CASE("failed final readback accepts only the exact prepared carrier on retry") {
  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  REQUIRE(ap::Start(saves));

  test::OnGameThread([&](ue::GameThread token) {
    constexpr int32_t kSlot = 2;
    int32_t request_slot = -1;
    bool resumed = false;
    const auto choose_slot = [&] {
      SUBCASE("implicit slot") {}
      SUBCASE("explicit slot before native selection") {
        game->slot = 1;
        request_slot = kSlot;
      }
    };
    SUBCASE("retry without reload") { choose_slot(); }
    SUBCASE("retry after Stop and Start") {
      resumed = true;
      choose_slot();
    }
    cv::Emit(token, {.data = cv::NewGame{}});
    game->fail_readback = true;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = request_slot, .async = true}));
    const auto original = game->table;
    REQUIRE_FALSE(cv::IsEmptySaveRecord(original));
    REQUIRE_FALSE(cv::IsInvalidatedSaveRecord(original));
    game->fail_readback = false;
    if (resumed) {
      ap::Stop();
      REQUIRE(ap::Start(saves));
      cv::Emit(token, {.data = cv::NewGame{}});
    }

    const auto foreign = cv::EncodeSaveRecord(kSlot, archipelago::SaveBinding::Create().Encode());
    REQUIRE(foreign);
    game->table = *foreign;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = kSlot, .async = true}));
    game->table = original;
    game->table[std::u16string(cv::kSaveRecordLength)] = 1;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = request_slot, .async = true}));
    game->table = original;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = 1, .async = true}));
    game->offline = false;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = request_slot, .async = true}));
    game->offline = true;

    const auto retry = ap::BeforeSave(token, {.slot = request_slot, .async = true});
    REQUIRE(retry);
    CHECK(retry->run);
    CHECK_EQ(retry->attempt == 0U, resumed);
    CHECK_EQ(game->table, original);
    game->slot = kSlot;
    game->field = true;
    Tick();
    CHECK_FALSE(ap::CharacterReady(token));
    Enter(token, kSlot, original);
    Tick();
    CHECK(ap::CharacterReady(token));
  });
}

TEST_CASE("the settled first snapshot waits for its slot without another lifecycle event") {
  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  REQUIRE(ap::Start(saves));

  test::OnGameThread([](ue::GameThread token) {
    cv::Emit(token, {.data = cv::NewGame{}});
    const auto first = ap::BeforeSave(token, {.slot = -1, .async = true});
    REQUIRE(first);
    REQUIRE(first->attempt != 0);
    const auto prepared = game->table;
    game->published_save_attempt = first->attempt;
    SUBCASE("transient wrong slot") { game->slot = 1; }
    SUBCASE("transient mode lookup error") { game->offline_known = false; }
    SUBCASE("confirmed Online mode") { game->offline = false; }
    game->field = true;
    cv::Emit(token, {.data = cv::NewGameSaved{}});
    Tick();
    CHECK_FALSE(ap::CharacterReady(token));

    game->slot = 2;
    game->offline_known = true;
    Tick();
    CHECK_EQ(ap::CharacterReady(token), game->offline);
    CHECK_EQ(game->table, prepared);
  });
}

TEST_CASE("attached ownership gates pickup and binding mutation on the live Offline slot") {
  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  {
    std::ofstream config(fixture.root / "archipelago.cfg");
    config << "server=ws://127.0.0.1:1\nslot=Vein\nchecks=delivery-rig\n";
    REQUIRE(config.good());
  }
  REQUIRE(ap::Start(saves));
  auto attached = archipelago::SaveBinding::Create();
  attached.seed = "CodeVeinDelivery";
  attached.slot = 1;
  attached.slot_name = "Vein";
  const archipelago::LogOwner owner{
      .seed = attached.seed, .slot = attached.slot, .slot_name = attached.slot_name, .save_id = {}};
  const auto foreign = archipelago::SaveBinding::Create();
  const auto attached_carrier = cv::EncodeSaveRecord(2, attached.Encode());
  const auto foreign_carrier = cv::EncodeSaveRecord(1, foreign.Encode());
  REQUIRE(attached_carrier);
  REQUIRE(foreign_carrier);
  constexpr int64_t kPriorCheck = 12345;
  const auto path =
      saves / "archipelago" / archipelago::CheckLog::SlotFileName(attached.seed, attached.slot);
  const auto foreign_path =
      saves / "archipelago" / archipelago::CheckLog::UnboundFileName(foreign.save_id);
  {
    archipelago::CheckLog baseline;
    REQUIRE(baseline.Open(path, owner) == archipelago::CheckLog::OpenResult::kCreated);
    REQUIRE(baseline.AppendCheck(kPriorCheck, "2026-01-01T00:00:00Z", "test"));
  }

  test::OnGameThread([&](ue::GameThread token) {
    Enter(token, 2, *attached_carrier);
    Tick();
    REQUIRE(ap::CharacterReady(token));
    SUBCASE("wrong native slot") {
      game->slot = 1;
      game->table = *foreign_carrier;
    }
    SUBCASE("unknown native slot") { game->slot_known = false; }
    SUBCASE("lost Offline mode") { game->offline = false; }
    CHECK_FALSE(ap::CharacterReady(token));

    const auto before = game->table;
    int applications = 0;
    const auto apply = [&](archipelago::Client&) -> Result<void> {
      ++applications;
      return {};
    };
    if (!game->slot_known || game->slot != 2) {
      CHECK_FALSE(ap::BeforeSave(token, {.slot = 2, .async = true}));
    }
    CHECK_FALSE(ap::WithBinding(token, 0, apply));
    CHECK_EQ(applications, 0);
    CHECK_EQ(game->invalidations, 0);
    CHECK(game->attempted_write.empty());
    CHECK_EQ(game->table, before);

    const cv::PickupEvidence pickup{.actor = "BP_FieldTriggerItem_Add4",
                                    .level = "St02_Underpass_GameBP",
                                    .held = true,
                                    .persistent = true};
    if (!game->slot_known) test::Logged().clear();
    cv::Emit(token, {.data = pickup});
    if (!game->slot_known) {
      const std::vector<std::string> expected{
          "error: identifying character for Archipelago pickup: injected slot lookup failure"};
      CHECK_EQ(test::Logged(), expected);
    }
    Tick();
    {
      archipelago::CheckLog log;
      CHECK(log.Open(path, owner) == archipelago::CheckLog::OpenResult::kOpened);
      CHECK_EQ(log.Checks(), std::vector<int64_t>{kPriorCheck});
    }
    CHECK_FALSE(fs::exists(foreign_path));

    game->slot_known = true;
    game->slot = 2;
    game->table = *attached_carrier;
    game->offline = true;
    REQUIRE(ap::CharacterReady(token));
    REQUIRE(ap::WithBinding(token, 0, apply));
    CHECK_EQ(applications, 1);
    CHECK_EQ(game->table, *attached_carrier);
    const auto reject_nested_save = [&](archipelago::Client&) -> Result<void> {
      game->slot = 1;
      CHECK_FALSE(ap::BeforeSave(token, {.slot = 2, .async = true}));
      game->slot = 2;
      return {};
    };
    REQUIRE(ap::WithBinding(token, 0, reject_nested_save));
    CHECK_EQ(game->replayed_saves, 0);
    const auto defer_nested_save = [&](archipelago::Client&) -> Result<void> {
      const auto explicit_slot = ap::BeforeSave(token, {.slot = 2, .async = true});
      const auto implicit_slot = ap::BeforeSave(token, {.slot = -1, .async = false});
      REQUIRE(explicit_slot);
      REQUIRE(implicit_slot);
      CHECK_FALSE(explicit_slot->run);
      CHECK_FALSE(implicit_slot->run);
      return {};
    };
    REQUIRE(ap::WithBinding(token, 0, defer_nested_save));
    CHECK_EQ(game->replayed_saves, 1);
    CHECK_EQ(game->table, *attached_carrier);
    cv::Emit(token, {.data = pickup});
    Tick();
    archipelago::CheckLog recovered;
    CHECK(recovered.Open(path, owner) == archipelago::CheckLog::OpenResult::kOpened);
    const std::vector<int64_t> expected{kPriorCheck, 591001};
    CHECK_EQ(recovered.Checks(), expected);

    Enter(token, 1, *foreign_carrier);
    Tick();
    Tick();
    CHECK_EQ(game->table, *foreign_carrier);
    archipelago::CheckLog other;
    CHECK(other.Open(foreign_path, {.seed = {}, .slot_name = {}, .save_id = foreign.save_id}) ==
          archipelago::CheckLog::OpenResult::kOpened);
    CHECK(other.Checks().empty());
  });
}

TEST_CASE(
    "a declared growth reaching 4,096 bytes is accepted and one byte more is refused before "
    "effects") {
  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  {
    std::ofstream config(fixture.root / "archipelago.cfg");
    config << "server=ws://127.0.0.1:1\nslot=Vein\nchecks=delivery-rig\n";
    REQUIRE(config.good());
  }
  REQUIRE(ap::Start(saves));
  // A near-full binding: unbound pickup grants stand in for whatever a long game accumulates.
  auto binding = archipelago::SaveBinding::Create();
  for (int64_t location = 1; binding.Encode().size() < cv::kSaveRecordLimit - 64; ++location) {
    binding.pickups.push_back({.player = -1, .location = location, .item = 0});
  }
  const std::size_t current = binding.Encode().size();
  const auto carrier = cv::EncodeSaveRecord(2, binding.Encode());
  REQUIRE(carrier);

  test::OnGameThread([&](ue::GameThread token) {
    Enter(token, 2, *carrier);
    Tick();
    REQUIRE(ap::CharacterReady(token));
    REQUIRE_EQ(game->table, *carrier);
    const int invalidations = game->invalidations;
    int applications = 0;
    const auto apply = [&](archipelago::Client& client) -> Result<void> {
      ++applications;
      CHECK_EQ(client.Binding().Encode().size(), current);
      return {};
    };

    CHECK_FALSE(ap::WithBinding(token, cv::kSaveRecordLimit - current + 1, apply));
    CHECK_EQ(applications, 0);
    CHECK_EQ(game->invalidations, invalidations);
    CHECK_EQ(game->table, *carrier);

    REQUIRE(ap::WithBinding(token, cv::kSaveRecordLimit - current, apply));
    CHECK_EQ(applications, 1);
    CHECK_EQ(game->table, *carrier);
  });
}

TEST_CASE("the mod is configured only by an archipelago.cfg beside the saves") {
  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  CHECK_FALSE(ap::Configured());
  REQUIRE(ap::Start(saves));  // no archipelago.cfg
  CHECK_FALSE(ap::Configured());
  ap::Stop();

  std::ofstream config(fixture.root / "archipelago.cfg");
  config << "server=ws://127.0.0.1:1\nslot=Vein\nchecks=delivery-rig\n";
  config.close();
  REQUIRE(config.good());
  REQUIRE(ap::Start(saves));
  CHECK(ap::Configured());
  ap::Stop();
  CHECK_FALSE(ap::Configured());
}

TEST_CASE("a new game in Online mode is told it won't be Archipelago's, only with a config") {
  const RuntimeFixture fixture;
  fake::Server server;
  const auto endpoint = server.Url();
  server.Stop();
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  bool configured = false;
  SUBCASE("configured") { configured = true; }
  SUBCASE("no archipelago.cfg") {}
  if (configured) {
    std::ofstream config(fixture.root / "archipelago.cfg");
    config << "server=" << endpoint << "\nslot=Vein\nchecks=delivery-rig\n";
    REQUIRE(config.good());
  }
  REQUIRE(ap::Start(saves));

  game->offline = false;
  test::Logged().clear();
  test::OnGameThread([](ue::GameThread token) {
    cv::Emit(token, {.data = cv::NewGame{}});
    CHECK(ap::BeforeSave(token, {.slot = 0, .async = true}).has_value());
  });
  CHECK(game->table.empty());
  const auto notices = std::ranges::count_if(test::Logged(), [](const std::string& line) {
    return line.starts_with("info: Archipelago: the game is in Online mode, so this new character");
  });
  CHECK_EQ(notices, configured ? 1 : 0);
  CHECK(game->notices.empty());

  game->field = true;
  Tick();
  test::OnGameThread([](ue::GameThread token) { cv::Emit(token, {.data = cv::NewGameSaved{}}); });
  for (int tick = 0; tick < 45; ++tick) Tick();
  REQUIRE_EQ(game->notices.size(), configured ? 1 : 0);
  if (configured) {
    CHECK_EQ(game->notices.front(),
             "Archipelago: Online mode. Quit to the title, choose Offline and start a new game.");
  }
  CHECK(game->table.empty());
}

TEST_CASE("an empty prepared carrier cannot publish an unbound native capture") {
  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  REQUIRE(ap::Start(saves));

  test::OnGameThread([](ue::GameThread token) {
    cv::Emit(token, {.data = cv::NewGame{}});
    const auto first = ap::BeforeSave(token, {.slot = -1, .async = true});
    REQUIRE(first);
    REQUIRE(first->attempt != 0);
    const auto prepared = game->table;
    game->table.clear();
    game->offline = false;
    const auto unbound = ap::BeforeSave(token, {.slot = -1, .async = true});
    CHECK_FALSE(unbound);
    if (unbound) CHECK_EQ(unbound->attempt, 0U);
    CHECK(game->table.empty());
    game->offline_known = false;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = 2, .async = true}));
    CHECK(game->table.empty());
    game->offline = true;
    game->offline_known = true;
    game->field = true;
    Tick();
    CHECK_FALSE(ap::CharacterReady(token));
    const auto recovered = ap::BeforeSave(token, {.slot = 2, .async = true});
    REQUIRE(recovered);
    REQUIRE(recovered->attempt != 0);
    CHECK_NE(recovered->attempt, first->attempt);
    CHECK_EQ(game->table, prepared);
    game->published_save_attempt = recovered->attempt;
    cv::Emit(token, {.data = cv::NewGameSaved{}});
    Tick();
    CHECK(ap::CharacterReady(token));
  });
}

TEST_CASE("failed readback of a same-ID rewrite can still verify the first native save") {
  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  REQUIRE(ap::Start(saves));

  test::OnGameThread([&](ue::GameThread token) {
    cv::Emit(token, {.data = cv::NewGame{}});
    const auto first = ap::BeforeSave(token, {.slot = -1, .async = true});
    REQUIRE(first);
    REQUIRE(first->attempt != 0);
    const auto prepared = game->table;
    game->table.clear();
    game->fail_readback = true;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = -1, .async = true}));
    CHECK_EQ(game->table, prepared);
    game->fail_readback = false;
    bool resumed = false;
    SUBCASE("retry in the same generation") {}
    SUBCASE("retry after Stop and Start") {
      ap::Stop();
      REQUIRE(ap::Start(saves));
      cv::Emit(token, {.data = cv::NewGame{}});
      resumed = true;
    }
    SUBCASE("a cleared rewrite invalidates the earlier publication") {
      const auto sync = ap::BeforeSave(token, {.slot = -1, .async = false});
      REQUIRE(sync);
      CHECK_EQ(sync->attempt, 0U);
      game->published_save_attempt = first->attempt;
      game->field = true;
      cv::Emit(token, {.data = cv::NewGameSaved{}});
      Tick();
      CHECK_FALSE(ap::CharacterReady(token));
      return;
    }

    game->table.clear();
    REQUIRE(cv::InvalidateSaveRecord(token));
    const auto marker = game->table;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = -1, .async = true}));
    CHECK_EQ(game->table, marker);
    game->table.clear();
    CHECK_FALSE(ap::BeforeSave(token, {.slot = -1, .async = true}));
    CHECK(game->table.empty());
    auto cleared = prepared;
    for (auto& entry : cleared) entry.second = 0;
    REQUIRE(cv::IsEmptySaveRecord(cleared));
    game->table = cleared;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = 2, .async = true}));
    CHECK_EQ(game->table, cleared);
    game->table = prepared;
    game->table.emplace(std::u16string(cv::kSaveRecordPrefix) + u"999", 1);
    CHECK_FALSE(ap::BeforeSave(token, {.slot = -1, .async = true}));
    game->table = prepared;
    const auto retried = ap::BeforeSave(token, {.slot = -1, .async = true});
    REQUIRE(retried);
    CHECK_EQ(retried->attempt == 0U, resumed);
    CHECK_NE(retried->attempt, first->attempt);
    CHECK_EQ(game->table, prepared);
    game->field = true;
    Tick();
    CHECK_FALSE(ap::CharacterReady(token));
    game->published_save_attempt = retried->attempt;
    cv::Emit(token, {.data = cv::NewGameSaved{}});
    Tick();
    CHECK_EQ(ap::CharacterReady(token), !resumed);
    Enter(token, 2, prepared);
    Tick();
    CHECK(ap::CharacterReady(token));
  });
}

TEST_CASE("an interrupted write loses repair permission after a recovery readback failure") {
  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  REQUIRE(ap::Start(saves));
  test::OnGameThread([&](ue::GameThread token) {
    cv::Emit(token, {.data = cv::NewGame{}});
    game->fail_write = true;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = -1, .async = true}));
    const auto expected = game->attempted_write;
    const auto invalidated = game->table;
    REQUIRE(cv::IsInvalidatedSaveRecord(invalidated));
    ap::Stop();
    REQUIRE(ap::Start(saves));
    cv::Emit(token, {.data = cv::NewGame{}});
    game->fail_write = false;
    game->fail_readback = true;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = -1, .async = true}));
    CHECK_EQ(game->table, expected);
    game->fail_readback = false;

    SUBCASE("retry before a second reload") {}
    SUBCASE("retry after a second reload") {
      ap::Stop();
      REQUIRE(ap::Start(saves));
      cv::Emit(token, {.data = cv::NewGame{}});
    }
    game->table = invalidated;
    CHECK_FALSE(ap::BeforeSave(token, {.slot = -1, .async = true}));
    CHECK_EQ(game->table, invalidated);
    game->table = expected;
    const auto retry = ap::BeforeSave(token, {.slot = -1, .async = true});
    REQUIRE(retry);
    CHECK(retry->run);
    CHECK_EQ(retry->attempt, 0U);
    CHECK_EQ(game->table, expected);
    game->field = true;
    Tick();
    CHECK_FALSE(ap::CharacterReady(token));
    Enter(token, 2, expected);
    Tick();
    CHECK(ap::CharacterReady(token));
  });
}

TEST_CASE("blocked unverified pickup requires the matching live Offline carrier") {
  const RuntimeFixture fixture;
  fake::Server server;
  ServeRig(server);
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  {
    std::ofstream config(fixture.root / "archipelago.cfg");
    config << "server=" << server.Url() << "\nslot=Vein\nchecks=delivery-rig\n";
    REQUIRE(config.good());
  }
  REQUIRE(ap::Start(saves));
  const auto binding = archipelago::SaveBinding::Create();
  const auto original = cv::EncodeSaveRecord(2, binding.Encode());
  const auto foreign = cv::EncodeSaveRecord(2, archipelago::SaveBinding::Create().Encode());
  REQUIRE(original);
  REQUIRE(foreign);
  const auto path = saves / "archipelago" / archipelago::CheckLog::UnboundFileName(binding.save_id);

  test::OnGameThread([&](ue::GameThread token) {
    game->table = *original;
    game->field = true;
    Tick();
    CHECK_FALSE(ap::CharacterReady(token));
    SUBCASE("matching delayed pickup") {}
    SUBCASE("foreign live carrier") { game->table = *foreign; }
    SUBCASE("wrong native slot") { game->slot = 1; }
    SUBCASE("unknown native slot") { game->slot_known = false; }
    SUBCASE("lost Offline mode") { game->offline = false; }
    const bool matches =
        game->slot_known && game->offline && game->slot == 2 && game->table == *original;
    cv::Emit(token, {.data = cv::PickupEvidence{.actor = "BP_FieldTriggerItem_Add4",
                                                .level = "St02_Underpass_GameBP",
                                                .held = true,
                                                .persistent = true}});
    Tick();
    CHECK_FALSE(fs::exists(path));
    game->offline = true;
    game->slot_known = true;
    Enter(token, 2, *original);
    Tick();
    REQUIRE(ap::CharacterReady(token));
    Tick();
    archipelago::CheckLog log;
    CHECK(log.Open(path, {.seed = {}, .slot_name = {}, .save_id = binding.save_id}) ==
          archipelago::CheckLog::OpenResult::kOpened);
    const std::vector<int64_t> expected =
        matches ? std::vector<int64_t>{591001} : std::vector<int64_t>{};
    CHECK(log.Checks().empty());
    CHECK_EQ(server.Count("Connect"), 0);
    aptest::ConsentTo(server.Url());
    Tick();
    CHECK_EQ(SlotChecks(saves, "CodeVeinDelivery"), expected);
  });
}

}  // namespace cvap
