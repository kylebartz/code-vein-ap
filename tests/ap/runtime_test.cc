// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "doctest/doctest.h"
#include "gml/archipelago/check_log.h"
#include "gml/archipelago/client.h"
#include "gml/archipelago/items.h"
#include "gml/mod.h"

#include "ap/save_binding.h"
#include "archipelago/tests/fake_server.h"
#include "base/error.h"
#include "cv/events.h"
#include "cv/fake_game_thread.h"
#include "cv/flow.h"
#include "cv/save.h"
#include "cv/save_record.h"
#include "support/fake_host.h"
#include "ue/game_thread.h"

namespace cvap {
namespace {

namespace fs = std::filesystem;
namespace archipelago = gml::archipelago;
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
  bool title = false;
  bool fail_write = false;
  bool fail_readback = false;
  bool slot_known = true;
};

Game* game = nullptr;

}  // namespace

namespace cv {

Result<SaveRecord> ReadSaveRecord(ue::GameThread /*game_thread*/) { return game->table; }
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
Result<void> RequireOfflineField(ue::GameThread game_thread) {
  if (!InField(game_thread) || !game->offline) return Fail("outside the Offline field");
  return {};
}
Result<void> InvalidateSaveRecord(ue::GameThread /*game_thread*/) {
  ++game->invalidations;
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

}  // namespace cv

namespace {

struct RuntimeFixture {
  RuntimeFixture() {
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
  RuntimeFixture(const RuntimeFixture&) = delete;
  RuntimeFixture& operator=(const RuntimeFixture&) = delete;
  RuntimeFixture(RuntimeFixture&&) = delete;
  RuntimeFixture& operator=(RuntimeFixture&&) = delete;
  ~RuntimeFixture() {
    test::Jobs().clear();
    ap::Stop();
    gml::mod::CurrentHost() = prior_host;
    game = nullptr;
    std::error_code ignored;
    fs::remove_all(root, ignored);
  }

  mutable Game fake_game;
  const gml::mod::Host prior_host = gml::mod::CurrentHost();
  HostState saved_state;
  fs::path root =
      fs::temp_directory_path() / ("cvap-runtime-" + archipelago::SaveBinding::Create().save_id);
};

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

}  // namespace

TEST_CASE("a first write retry keeps its ID and only a verified character reports the rig pickup") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom([](fake::Room& room) {
    room.seed = "CodeVeinDelivery";
    room.game = "Code Vein";
    room.slot_name = "Vein";
    room.players = {{1, "Vein"}};
    room.games = {{1, "Code Vein"}};
    room.locations[591001] = {.item = 100, .receiver = 1};
  });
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
                                                .gained = true}});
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
  CHECK(log.HasCheck(591001));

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
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.WithRoom([](const fake::Room& room) { return room.checked.contains(591001); });
  }));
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
                                                .gained = true}});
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
                                                .gained = true}});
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
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  {
    std::ofstream config(fixture.root / "archipelago.cfg");
    config << "server=ws://127.0.0.1:1\nslot=Vein\nchecks=delivery-rig\n";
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
    const cv::PickupEvidence pickup{
        .actor = "BP_FieldTriggerItem_Add4", .level = "St02_Underpass_GameBP", .gained = true};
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
    CHECK_EQ(log.Checks(), expected);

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
  const auto attached = archipelago::SaveBinding::Create();
  const auto foreign = archipelago::SaveBinding::Create();
  const auto attached_carrier = cv::EncodeSaveRecord(2, attached.Encode());
  const auto foreign_carrier = cv::EncodeSaveRecord(1, foreign.Encode());
  REQUIRE(attached_carrier);
  REQUIRE(foreign_carrier);
  constexpr int64_t kPriorCheck = 12345;
  const auto path =
      saves / "archipelago" / archipelago::CheckLog::UnboundFileName(attached.save_id);
  const auto foreign_path =
      saves / "archipelago" / archipelago::CheckLog::UnboundFileName(foreign.save_id);
  {
    archipelago::CheckLog baseline;
    REQUIRE(baseline.Open(path, {.seed = {}, .slot_name = {}, .save_id = attached.save_id}) ==
            archipelago::CheckLog::OpenResult::kCreated);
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

    const cv::PickupEvidence pickup{
        .actor = "BP_FieldTriggerItem_Add4", .level = "St02_Underpass_GameBP", .gained = true};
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
      CHECK(log.Open(path, {.seed = {}, .slot_name = {}, .save_id = attached.save_id}) ==
            archipelago::CheckLog::OpenResult::kOpened);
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
    CHECK(recovered.Open(path, {.seed = {}, .slot_name = {}, .save_id = attached.save_id}) ==
          archipelago::CheckLog::OpenResult::kOpened);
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
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  {
    std::ofstream config(fixture.root / "archipelago.cfg");
    config << "server=ws://127.0.0.1:1\nslot=Vein\nchecks=delivery-rig\n";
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
                                                .gained = true}});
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
    CHECK_EQ(log.Checks(), expected);
  });
}

}  // namespace cvap
