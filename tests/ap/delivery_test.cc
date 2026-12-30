// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/delivery.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <new>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "doctest/doctest.h"
#include "gml/archipelago/client.h"
#include "gml/archipelago/item_list_cache.h"
#include "gml/archipelago/items.h"
#include "gml/archipelago/location_cache.h"
#include "gml/archipelago/session.h"

#include "../../src/ap/internal/ap/runtime.h"
#include "ap/chat_feed.h"
#include "ap/chat_hud.h"
#include "ap/connection_menu.h"
#include "ap/fake_runtime.h"
#include "ap/generated.h"
#include "ap/menu_actions.h"
#include "ap/outbound_row.h"
#include "ap/rig.h"
#include "ap/save_binding.h"
#include "archipelago/tests/client_test_access.h"
#include "archipelago/tests/fake_server.h"
#include "base/error.h"
#include "cv/arena_gate.h"
#include "cv/events.h"
#include "cv/fake_game_thread.h"
#include "cv/flow.h"
#include "cv/grants.h"
#include "cv/partner.h"
#include "cv/pickups.h"
#include "cv/save.h"
#include "cv/save_record.h"
#include "support/fake_host.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap {
namespace {

namespace fs = std::filesystem;
namespace archipelago = gml::archipelago;
using aptest::Enter;
using aptest::game;
using aptest::RuntimeFixture;
using aptest::Tick;
using Mode = archipelago::ItemBatch::Mode;

constexpr std::string_view kConsumable =
    "CodeVein/Content/Items/Category/Recovery/DA_Item_Expendables_Recovery_1";
constexpr std::string_view kOwnReward =
    "CodeVein/Content/Items/Category/BuildUpWeapon/DA_Item_BuildUp_EnhanceWeapon_1";
constexpr std::string_view kActivation =
    "CodeVein/Content/Items/Category/BuildUpPlayer/DA_Item_BuildUp_EnhancePlayer_2";
// The bound covers any reason up to the longest one's length; '%' escapes to three bytes.
const std::string kEscaped(ap::kMaxReasonBytes, '%');
const std::array<std::string_view, 5> kReasons = {ap::kUnknownItemReason, ap::kNotGivenReason,
                                                  ap::kRegenModeReason, ap::kRegenCapReason,
                                                  kEscaped};

// --- The growth bound, against the library's own encoding.

archipelago::SaveBinding WideBinding() {
  auto binding = archipelago::SaveBinding::Create();
  binding.seed = "seed";
  binding.slot = 2147483647;
  binding.slot_name = "Vein";
  return binding;
}

archipelago::Item WideItem(int64_t index) {
  return {.index = index,
          .item = 9223372036854775807,
          .location = 9223372036854775807 - index,
          .player = 2147483647,
          .flags = 7};
}

std::size_t Size(const archipelago::ItemTracker& tracker) {
  return tracker.Binding().Encode().size();
}

TEST_CASE("the growth bound covers every report of a Found item, first and later holds") {
  for (const auto reason : kReasons) {
    archipelago::ItemTracker tracker;
    tracker.Load(WideBinding());
    tracker.UseCachedList({});
    for (int64_t n = 0; n < 2; ++n) {
      const auto item = WideItem(n);
      REQUIRE(tracker.Found(item.location, item.item, tracker.Binding().slot, item.flags));
      const auto bound = ap::DeliveryGrowth(tracker.Binding(), Mode::kFound, item);
      const auto before = Size(tracker);

      auto found = tracker;
      REQUIRE(found.MarkFound(item.location));
      CHECK_LE(Size(found), before + bound);
      REQUIRE(tracker.MarkFoundHeld(item.location, archipelago::HoldKind::kTemporary,
                                    std::string(reason)));
      CHECK_LE(Size(tracker), before + bound);
    }

    // A retry of a held location can replace its reason.
    tracker.RetryHeld();
    const auto batch = tracker.Take(1);
    REQUIRE_EQ(batch.items.size(), 1);
    const auto bound = ap::DeliveryGrowth(tracker.Binding(), Mode::kFound, batch.items.front());
    const auto before = Size(tracker);
    REQUIRE(tracker.MarkFoundHeld(batch.items.front().location, archipelago::HoldKind::kUnsupported,
                                  std::string(reason)));
    CHECK_LE(Size(tracker), before + bound);
  }
}

TEST_CASE("the growth bound covers an indexed item applied or held, across a digit boundary") {
  std::vector<archipelago::Item> items;
  items.reserve(11);
  for (int64_t index = 0; index < 11; ++index) items.push_back(WideItem(index));
  for (const auto reason : kReasons) {
    auto binding = WideBinding();
    binding.applied_count = 9;
    binding.fingerprint = archipelago::Fingerprint(std::span(items).first(9));
    for (int64_t index = 0; index < 9; ++index) {
      binding.held.push_back(
          {.index = index, .kind = archipelago::HoldKind::kTemporary, .reason = "x"});
    }
    archipelago::ItemTracker tracker;
    tracker.Load(binding);
    tracker.OnConnected();
    REQUIRE_EQ(tracker.OnReceived(0, items), archipelago::ItemLedger::Result::kApplied);
    // Load made the nine held entries due: hold them again with the longer reason.
    for (int64_t index = 0; index < 9; ++index) {
      const auto batch = tracker.Take(1);
      REQUIRE_EQ(batch.mode, Mode::kRetry);
      const auto& item = batch.items.front();
      const auto bound = ap::DeliveryGrowth(tracker.Binding(), batch.mode, item);
      const auto before = Size(tracker);
      REQUIRE(tracker.MarkHeld(item.index, archipelago::HoldKind::kTemporary, std::string(reason)));
      CHECK_LE(Size(tracker), before + bound);
    }

    const auto batch = tracker.Take(1);
    REQUIRE_EQ(batch.items.size(), 1);
    REQUIRE_EQ(batch.items.front().index, 9);
    const auto bound = ap::DeliveryGrowth(tracker.Binding(), batch.mode, batch.items.front());
    const auto before = Size(tracker);
    auto applied = tracker;
    REQUIRE(applied.MarkApplied(9));
    CHECK_LE(Size(applied), before + bound);
    REQUIRE(tracker.MarkHeld(9, archipelago::HoldKind::kUnsupported, std::string(reason)));
    CHECK_LE(Size(tracker), before + bound);
  }
}

// --- Grant outcomes and the room's option (docs/scope.md).

TEST_CASE("a grant counts as given only if the game added something or already had it") {
  CHECK_EQ(ap::Classify(
               3, cv::GrantResult{.added = 3, .stored = 0, .already_owned = false, .notice = {}}),
           ap::Grant::kApplied);
  CHECK_EQ(ap::Classify(
               3, cv::GrantResult{.added = 1, .stored = 1, .already_owned = false, .notice = {}}),
           ap::Grant::kPartial);
  CHECK_EQ(ap::Classify(
               3, cv::GrantResult{.added = 0, .stored = 0, .already_owned = false, .notice = {}}),
           ap::Grant::kNotGiven);
  CHECK_EQ(ap::Classify(
               1, cv::GrantResult{.added = 0, .stored = 0, .already_owned = true, .notice = {}}),
           ap::Grant::kApplied);
  CHECK_EQ(ap::Classify(1, Fail("refused")), ap::Grant::kNotGiven);
}

TEST_CASE("the Regen option is manual unless the room turns it on") {
  CHECK_EQ(ap::ParseRegenMode("{}"), ap::RegenMode::kManual);
  CHECK_EQ(ap::ParseRegenMode(R"({"auto_use_regen_factors": 0})"), ap::RegenMode::kManual);
  CHECK_EQ(ap::ParseRegenMode(R"({"auto_use_regen_factors": false})"), ap::RegenMode::kManual);
  CHECK_EQ(ap::ParseRegenMode(R"({"auto_use_regen_factors": 1})"), ap::RegenMode::kAuto);
  CHECK_EQ(ap::ParseRegenMode(R"({"auto_use_regen_factors": true})"), ap::RegenMode::kAuto);
  CHECK_EQ(ap::ParseRegenMode(R"({"auto_use_regen_factors": "yes"})"), ap::RegenMode::kUnknown);
  CHECK_EQ(ap::ParseRegenMode("not json"), ap::RegenMode::kUnknown);
}

// --- Delivery through the runtime, on the #19 fixture's IDs (tools/README.md).

constexpr int32_t kSlot = 1;

void RigRoom(fake::Room& room) {
  room.seed = std::string(ap::kRigSeed);
  room.game = "Code Vein";
  room.slot_name = "Vein";
  room.players = {{1, "Vein"}, {2, "Script"}};
  room.games = {{1, "Code Vein"}, {2, "Code Vein"}};
  room.locations[ap::kRigPickup] = {.item = ap::kRigOwnReward, .receiver = 1};
}

archipelago::Item Remote(int64_t index, int64_t location, int64_t item = ap::kRigConsumable) {
  return {.index = index, .item = item, .location = location, .player = 2, .flags = 0};
}

cv::SaveRecord BoundCarrier() {
  auto binding = archipelago::SaveBinding::Create();
  binding.seed = std::string(ap::kRigSeed);
  binding.slot = ap::kRigSlot;
  binding.slot_name = "Vein";
  auto record = cv::EncodeSaveRecord(kSlot, binding.Encode());
  REQUIRE(record);
  return *record;
}

std::optional<archipelago::SaveBinding> Decoded(const cv::SaveRecord& record) {
  const auto encoded = cv::DecodeSaveRecord(kSlot, record);
  if (!encoded || !encoded->has_value()) return std::nullopt;
  return archipelago::SaveBinding::Decode(encoded->value());
}

std::optional<archipelago::SaveBinding> LiveBinding() { return Decoded(game->table); }

// The live binding, which the test requires to decode.
archipelago::SaveBinding Live() {
  const auto binding = LiveBinding();
  REQUIRE(binding.has_value());
  return binding.value_or(archipelago::SaveBinding{});
}

int64_t Count(std::string_view asset) {
  const auto found = game->inventory.find(asset);
  return found == game->inventory.end() ? 0 : found->second;
}

// The saves folder with the rig's settings for `endpoint`.
fs::path Install(const RuntimeFixture& fixture, const std::string& endpoint) {
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  std::ofstream config(fixture.root / "archipelago.cfg");
  config << "server=" << endpoint << "\nslot=Vein\nchecks=delivery-rig\n";
  REQUIRE(config.good());
  return saves;
}

void EnterBound(const cv::SaveRecord& record) {
  test::OnGameThread([&](ue::GameThread token) { Enter(token, kSlot, record); });
}

void TakeAdd4() {
  test::OnGameThread([](ue::GameThread token) {
    cv::Emit(token, {.data = cv::PickupEvidence{.actor = "BP_FieldTriggerItem_Add4",
                                                .level = "St02_Underpass_GameBP",
                                                .held = true,
                                                .persistent = true}});
  });
}

bool Applied(int64_t count) {
  return LiveBinding().value_or(archipelago::SaveBinding{}).applied_count == count;
}

// A native save of the live character: the guard writes the binding, then the "file" is kept.
cv::SaveRecord Save() {
  cv::SaveRecord saved;
  test::OnGameThread([&](ue::GameThread token) {
    REQUIRE(cv::RequestCharacterSave(token, {.slot = -1, .async = false}).value_or(false));
    saved = game->table;
  });
  return saved;
}

void Reload(const cv::SaveRecord& saved) {
  test::OnGameThread([&](ue::GameThread token) {
    game->field = false;
    cv::Emit(token,
             {.data = cv::SaveUnloaded{.via = "ToTitle_FromFieldAsHost_ViaQuitGameNormaly"}});
    Tick();
    Enter(token, kSlot, saved);
  });
}

TEST_CASE("identical receipts at two indices both arrive and a reconnect replaces nothing") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom([](fake::Room& room) {
    RigRoom(room);
    room.items = {Remote(0, 591002), Remote(1, 591003)};
  });
  test::Logged().clear();
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  EnterBound(BoundCarrier());
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(2);
  }));
  CHECK_EQ(Count(kConsumable), 2);
  CHECK_EQ(game->grants, 2);
  // A backlog is given silently with one summary once its last item is in (SPEC Part 2).
  const auto summaries = std::ranges::count(
      test::Logged(), std::string("info: Archipelago: received 2 items while away"));
  CHECK_EQ(summaries, 1);

  // Spending one is the player's business: N, not the inventory, says what was received.
  --game->inventory[std::string(kConsumable)];
  // The client scouts once it has the new connection's Connected and its full item list.
  const auto scouts = server.Count("LocationScouts");
  server.Drop();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("LocationScouts") > scouts;
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(Count(kConsumable), 1);
  CHECK_EQ(game->grants, 2);
  CHECK(Applied(2));
}

TEST_CASE("an older save replays only the deliveries it does not have") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom([](fake::Room& room) {
    RigRoom(room);
    room.items = {Remote(0, 591002)};
  });
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  EnterBound(BoundCarrier());
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(1);
  }));
  const auto older = Save();
  const auto older_inventory = game->inventory;

  server.Give({Remote(1, 591003)});
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(2);
  }));
  CHECK_EQ(game->grants, 2);

  // Reloading the older file restores its inventory with its binding.
  game->inventory = older_inventory;
  Reload(older);
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(2);
  }));
  CHECK_EQ(game->grants, 3);
  CHECK_EQ(Count(kConsumable), 2);
}

TEST_CASE("an unsafe game waits, and a grant that fails or adds nothing is held and retried") {
  bool fail = false;
  SUBCASE("the game adds nothing") {}
  SUBCASE("the game refuses the grant") { fail = true; }
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom([](fake::Room& room) {
    RigRoom(room);
    room.items = {Remote(0, 591002)};
  });
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  game->grant_ready = false;
  EnterBound(BoundCarrier());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > 0;
  }));
  for (int tick = 0; tick < 50; ++tick) Tick();
  CHECK_EQ(game->grants, 0);
  const auto waiting = Live();
  CHECK_EQ(waiting.applied_count, 0);
  CHECK(waiting.held.empty());

  game->grant_ready = true;
  game->fail_grant = fail;
  if (!fail) game->grant_limit = 0;
  test::Logged().clear();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(1);
  }));
  const auto held = Live();
  REQUIRE_EQ(held.held.size(), 1);
  CHECK_EQ(held.held.front().reason, ap::kNotGivenReason);
  // One hold is one log line, with the game's cause (docs/standards/errors.md).
  const auto holds = std::ranges::count_if(test::Logged(), [](const std::string& line) {
    return line.find("held") != std::string::npos;
  });
  CHECK_EQ(holds, 1);
  // An expected deferral stays saveable.
  const auto saved = Save();
  CHECK(cv::DecodeSaveRecord(kSlot, saved).has_value());

  // Leaving and returning to a safe state is the retry's safe point.
  game->fail_grant = false;
  game->grant_limit.reset();
  // The check for it runs about once a second (60 ticks).
  game->grant_ready = false;
  for (int tick = 0; tick < 60; ++tick) Tick();
  game->grant_ready = true;
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Count(kConsumable) == 1;
  }));
  const auto retried = Live();
  CHECK(retried.held.empty());
  CHECK_EQ(Count(kConsumable), 1);
}

TEST_CASE("an own-world item is given once offline from the cache and its receipt is absorbed") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom(RigRoom);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  EnterBound(BoundCarrier());
  // The first connection caches the scout and the item list.
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("LocationScouts") > 0 &&
           fs::exists(fixture.root / "SaveGames" / "archipelago" /
                      archipelago::LocationCache::FileName(ap::kRigSeed, ap::kRigSlot));
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  server.Stop();
  for (int tick = 0; tick < 20; ++tick) Tick();

  TakeAdd4();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Count(kOwnReward) == 1;
  }));
  const auto found = Live();
  CHECK(found.PickedUp(ap::kRigSlot, ap::kRigPickup));
  CHECK_EQ(found.applied_count, 0);

  // The matching receipt is applied silently and reaches the file with the next save.
  server.Start();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    (void)Save();
    return Applied(1);
  }));
  CHECK_FALSE(
      LiveBinding().value_or(archipelago::SaveBinding{}).PickedUp(ap::kRigSlot, ap::kRigPickup));
  CHECK_EQ(Count(kOwnReward), 1);
  CHECK_EQ(game->grants, 1);
}

TEST_CASE("an own-world receipt that arrives before its grant is given once, as the server's") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom(RigRoom);
  const auto saves = Install(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  game->grant_ready = false;
  EnterBound(BoundCarrier());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("LocationScouts") > 0;
  }));
  TakeAdd4();
  // The client has the server's receipt once its item list holds it.
  const auto receipt = archipelago::ItemListCache::FormatEntry(
      {.index = 0, .item = ap::kRigOwnReward, .location = ap::kRigPickup, .player = 1, .flags = 0});
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    std::ifstream cache(saves / "archipelago" /
                        archipelago::ItemListCache::FileName(ap::kRigSeed, ap::kRigSlot));
    const std::string text((std::istreambuf_iterator<char>(cache)), {});
    return text.find(receipt) != std::string::npos;
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(game->grants, 0);

  game->grant_ready = true;
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(1);
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(Count(kOwnReward), 1);
  CHECK_EQ(game->grants, 1);
}

TEST_CASE("a pickup with an unknown placement waits for the server") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom(RigRoom);
  const auto endpoint = server.Url();
  server.Stop();
  REQUIRE(ap::Start(Install(fixture, endpoint)));
  EnterBound(BoundCarrier());
  for (int tick = 0; tick < 20; ++tick) Tick();
  TakeAdd4();
  for (int tick = 0; tick < 50; ++tick) Tick();
  CHECK_EQ(game->grants, 0);

  server.Start();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(1);
  }));
  CHECK_EQ(Count(kOwnReward), 1);
  CHECK_EQ(game->grants, 1);
}

TEST_CASE(
    "a grant that changes the character or mode refuses to store through the old attachment") {
  // What the grant's game code changes after asking for a save.
  std::function<void()> change;
  SUBCASE("another active slot") {
    change = [] { game->slot = kSlot + 1; };
  }
  SUBCASE("Offline mode left") {
    change = [] { game->offline = false; };
  }
  SUBCASE("the active slot unresolved") {
    change = [] { game->slot_known = false; };
  }
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom([](fake::Room& room) {
    RigRoom(room);
    room.items = {Remote(0, 591002)};
  });
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  const auto carrier = BoundCarrier();
  EnterBound(carrier);
  game->during_grant = [&] {
    test::OnGameThread([](ue::GameThread token) {
      CHECK_EQ(cv::RequestCharacterSave(token, {.slot = -1, .async = true}).value_or(true), false);
    });
    change();
  };
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return game->grants == 1;
  }));
  game->during_grant = nullptr;
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK(cv::IsInvalidatedSaveRecord(game->table));
  // The deferred save ran once, inside the grant, and was never replayed.
  CHECK_EQ(game->replayed_saves, 1);
  CHECK_EQ(game->grants, 1);
  test::OnGameThread([](ue::GameThread token) {
    CHECK_FALSE(ap::BeforeSave(token, {.slot = -1, .async = false}).has_value());
  });
}

TEST_CASE("a save the grant asks for runs once afterwards with the item and its report") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom([](fake::Room& room) {
    RigRoom(room);
    room.items = {Remote(0, 591002)};
  });
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  EnterBound(BoundCarrier());
  game->during_grant = [] {
    test::OnGameThread([](ue::GameThread token) {
      CHECK_FALSE(cv::RequestCharacterSave(token, {.slot = -1, .async = true}).value_or(true));
    });
  };
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(1);
  }));
  game->during_grant = nullptr;
  // Once deferred inside the grant, once replayed with the pair in the record.
  CHECK_EQ(game->replayed_saves, 2);
  CHECK_EQ(Count(kConsumable), 1);
}

void RegenRoom(fake::Room& room) {
  RigRoom(room);
  room.locations[ap::kRigPickup] = {.item = ap::kRigActivation, .receiver = 1};
}

TEST_CASE("Regen factors are consumables unless the room uses them, up to the highest level") {
  const RuntimeFixture fixture;
  fake::Server server;
  // Read on the fake server's thread.
  std::atomic<bool> automatic = false;
  server.SetHook([&](fake::Conn& conn, const fake::json& command) {
    if (!automatic || command.value("cmd", "") != "Connect") return false;
    const auto room = server.WithRoom([](const fake::Room& r) { return r; });
    fake::json missing = fake::json::array();
    for (const auto& [id, placement] : room.locations) missing.push_back(id);
    fake::json reply =
        fake::json::array({{{"cmd", "Connected"},
                            {"team", 0},
                            {"slot", 1},
                            {"players", fake::json::array({{{"team", 0},
                                                            {"slot", 1},
                                                            {"alias", "Vein"},
                                                            {"name", "Vein"},
                                                            {"class", "NetworkPlayer"}}})},
                            {"missing_locations", missing},
                            {"checked_locations", fake::json::array()},
                            {"slot_data", {{"auto_use_regen_factors", 1}}},
                            {"slot_info",
                             {{"1",
                               {{"name", "Vein"},
                                {"game", "Code Vein"},
                                {"type", 1},
                                {"group_members", fake::json::array()},
                                {"class", "NetworkSlot"}}}}},
                            {"hint_points", 0}}});
    if (!room.items.empty()) reply.push_back(server.ReceivedItems(0));
    conn.Send(reply);
    return true;
  });
  std::vector<archipelago::Item> factors;
  factors.reserve(7);
  for (int64_t index = 0; index < 7; ++index) {
    factors.push_back(Remote(index, 592000 + index, ap::kRigActivation));
  }
  server.WithRoom([&](fake::Room& room) {
    RegenRoom(room);
    room.items = {factors[0]};
  });
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  EnterBound(BoundCarrier());
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(1);
  }));
  CHECK_EQ(Count(kActivation), 1);
  CHECK_EQ(game->heal_level, 0);

  // With the option on, each receipt raises the level to the count received, at least.
  automatic = true;
  server.WithRoom(
      [&](fake::Room& room) { room.items = std::vector(factors.begin(), factors.end()); });
  const auto connects = server.Count("Connect");
  server.Drop();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > connects && Applied(7);
  }));
  CHECK_EQ(game->heal_level, cv::kMaxActivationLevel);
  const auto capped = Live();
  REQUIRE_EQ(capped.held.size(), 1);
  CHECK_EQ(capped.held.front().index, 6);
  CHECK_EQ(capped.held.front().kind, archipelago::HoldKind::kUnsupported);
  CHECK_EQ(capped.held.front().reason, ap::kRegenCapReason);
  CHECK_EQ(Count(kActivation), 1);
}

TEST_CASE("an own-world factor held offline for the Regen option keeps a saveable version 2") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom(RegenRoom);
  const auto saves = Install(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  EnterBound(BoundCarrier());
  // The offline Found below needs the first connection's cached scout.
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return fs::exists(saves / "archipelago" /
                      archipelago::LocationCache::FileName(ap::kRigSeed, ap::kRigSlot));
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  server.Stop();
  const auto saved = Save();

  // A cold start offline has not seen the room's option.
  test::OnGameThread([](ue::GameThread token) {
    game->field = false;
    cv::Emit(token, {.data = cv::SaveUnloaded{}});
    Tick();
  });
  test::Jobs().clear();
  ap::Stop();
  REQUIRE(ap::Start(saves));
  EnterBound(saved);
  for (int tick = 0; tick < 20; ++tick) Tick();
  TakeAdd4();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return LiveBinding().value_or(archipelago::SaveBinding{}).held_found.size() == 1;
  }));
  CHECK_EQ(game->grants, 0);
  const auto held = Save();
  const auto encoded = cv::DecodeSaveRecord(kSlot, held);
  REQUIRE(encoded.has_value());
  CHECK(encoded.value_or(std::nullopt).value_or("").starts_with("archipelago-save 2 "));
  const auto binding = Decoded(held).value_or(archipelago::SaveBinding{});
  REQUIRE_EQ(binding.held_found.size(), 1);
  CHECK_EQ(binding.held_found.front().reason, ap::kRegenModeReason);

  server.Start();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Count(kActivation) == 1;
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(game->grants, 1);
}

TEST_CASE("a character loaded offline after another one's room waits for its own option") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom(RegenRoom);
  const auto saves = Install(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  EnterBound(BoundCarrier());
  // Character A's connection delivers the room's option and caches the scout for B's Found.
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return fs::exists(saves / "archipelago" /
                      archipelago::LocationCache::FileName(ap::kRigSeed, ap::kRigSlot));
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();

  // To the title, which queues A's disconnect, then character B with the server gone, before
  // the mod has handled the Disconnected event.
  test::OnGameThread([](ue::GameThread token) {
    game->field = false;
    cv::Emit(token,
             {.data = cv::SaveUnloaded{.via = "ToTitle_FromFieldAsHost_ViaQuitGameNormaly"}});
  });
  server.Stop();
  EnterBound(BoundCarrier());
  TakeAdd4();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return LiveBinding().value_or(archipelago::SaveBinding{}).held_found.size() == 1 ||
           game->grants > 0;
  }));
  CHECK_EQ(game->grants, 0);
  const auto held = Live();
  REQUIRE_EQ(held.held_found.size(), 1);
  CHECK_EQ(held.held_found.front().reason, ap::kRegenModeReason);

  server.Start();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Count(kActivation) == 1;
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(Count(kActivation), 1);
  CHECK_EQ(game->grants, 1);
}

// --- A generated room (data/README.md): the catalog's IDs and the apworld's slot data.

constexpr std::string_view kGeneratedSeed = "77777777777777777777";
constexpr int64_t kAdd4 = 611000;
constexpr int64_t kHeavyAxeItem = 610001;
// data/catalog.json's Heavy Axe article.
constexpr std::string_view kHeavyAxe =
    "CodeVein/Content/Characters/Blueprints/Player/Weapons/Hammer/DA_WeaponArticle_Hammer_B";
// The apworld's slot data for the sample YAML (apworld/codevein/__init__.py).
const fake::json kGeneratedSlotData = {
    {"slot_data_version", 1},
    {"data_version", 2},
    {"goal", "oliver"},
    {"features", {{"extra_pickups", false}, {"oliver_seal", false}}}};

void GeneratedRoom(fake::Room& room) {
  RigRoom(room);
  room.seed = std::string(kGeneratedSeed);
  room.locations.clear();
  // Add4's Heavy Axe goes to Script; Script's UC4 sent Vein a Heavy Axe.
  room.locations[kAdd4] = {.item = kHeavyAxeItem, .receiver = 2};
  room.locations[611001] = {.item = 610000, .receiver = 1};
}

// Connected as the fake server answers it, with `slot_data` and the room's players and games.
fake::json ConnectedReply(fake::Server& server, const fake::json& slot_data) {
  const auto room = server.WithRoom([](const fake::Room& r) { return r; });
  fake::json missing = fake::json::array();
  for (const auto& [id, placement] : room.locations) {
    if (!room.checked.contains(id)) missing.push_back(id);
  }
  fake::json players = fake::json::array();
  fake::json slots = fake::json::object();
  for (const auto& [slot, name] : room.players) {
    players.push_back(
        {{"team", 0}, {"slot", slot}, {"alias", name}, {"name", name}, {"class", "NetworkPlayer"}});
    slots[std::to_string(slot)] = {{"name", name},
                                   {"game", room.games.at(slot)},
                                   {"type", 1},
                                   {"group_members", fake::json::array()},
                                   {"class", "NetworkSlot"}};
  }
  fake::json reply = fake::json::array({{{"cmd", "Connected"},
                                         {"team", 0},
                                         {"slot", 1},
                                         {"players", players},
                                         {"missing_locations", missing},
                                         {"checked_locations", fake::json(room.checked)},
                                         {"slot_data", slot_data},
                                         {"slot_info", slots},
                                         {"hint_points", 0}}});
  if (!room.items.empty()) reply.push_back(server.ReceivedItems(0));
  return reply;
}

// Answers Connect as the fake server does, with `slot_data` (read on the server's thread).
void AnswerWithSlotData(fake::Server& server, const fake::json& slot_data) {
  server.SetHook([&server, slot_data](fake::Conn& conn, const fake::json& command) {
    if (command.value("cmd", "") != "Connect") return false;
    conn.Send(ConnectedReply(server, slot_data));
    return true;
  });
}

fs::path InstallGenerated(const RuntimeFixture& fixture, const std::string& endpoint) {
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  std::ofstream config(fixture.root / "archipelago.cfg");
  config << "server=" << endpoint << "\nslot=Vein\n";
  REQUIRE(config.good());
  return saves;
}

cv::SaveRecord Carrier(std::string_view seed) {
  auto binding = archipelago::SaveBinding::Create();
  binding.seed = std::string(seed);
  binding.slot = kSlot;
  binding.slot_name = "Vein";
  auto record = cv::EncodeSaveRecord(kSlot, binding.Encode());
  REQUIRE(record);
  return *record;
}

bool Sent(const fake::Server& server, int64_t location) {
  return std::ranges::any_of(server.Commands("LocationChecks"), [&](const fake::json& command) {
    return std::ranges::contains(command["locations"], fake::json(location));
  });
}

TEST_CASE("a generated room gets Add4 as its catalog check and gives the catalog's articles") {
  const RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, kGeneratedSlotData);
  server.WithRoom([](fake::Room& room) {
    GeneratedRoom(room);
    room.items = {Remote(0, 611001, kHeavyAxeItem), Remote(1, 611002, kHeavyAxeItem)};
  });
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(2);
  }));
  // Two identical receipts at distinct indices are two axes.
  CHECK_EQ(Count(kHeavyAxe), 2);

  TakeAdd4();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Sent(server, kAdd4);
  }));
  CHECK_FALSE(Sent(server, ap::kRigPickup));
  CHECK_EQ(game->grants, 2);
}

TEST_CASE("a generated room's Seal is applied as the save's receipt with no game grant") {
  const RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, kGeneratedSlotData);
  // data/catalog.json: Oliver's Seal, sent by Script's UC4 before a Heavy Axe.
  server.WithRoom([](fake::Room& room) {
    GeneratedRoom(room);
    room.items = {Remote(0, 611001, 610004), Remote(1, 611002, kHeavyAxeItem)};
  });
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(2);
  }));
  CHECK(Live().held.empty());
  CHECK_EQ(game->grants, 1);
  CHECK_EQ(Count(kHeavyAxe), 1);
}

TEST_CASE("slot data the mod cannot read gives nothing and keeps the character offline") {
  const RuntimeFixture fixture;
  fake::Server server;
  // The #18 rig's slot data: not the generated contract.
  AnswerWithSlotData(server, {{"auto_use_regen_factors", 0}});
  server.WithRoom([](fake::Room& room) {
    GeneratedRoom(room);
    room.items = {Remote(0, 611001, kHeavyAxeItem)};
  });
  test::Logged().clear();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > 0 && server.OpenConnections() == 0;
  }));
  for (int tick = 0; tick < 40; ++tick) Tick();
  CHECK_EQ(server.Count("Connect"), 1);
  CHECK_EQ(game->grants, 0);
  CHECK(Applied(0));
  CHECK(std::ranges::contains(test::Logged(),
                              std::string("error: Archipelago: the room's slot data does not match "
                                          "this mod version. Staying offline")));
}

TEST_CASE("the rig and a generated room never take each other's items or checks") {
  SUBCASE("a rig character holds a catalog item") {
    const RuntimeFixture fixture;
    fake::Server server;
    server.WithRoom([](fake::Room& room) {
      RigRoom(room);
      room.items = {Remote(0, 591002, kHeavyAxeItem)};
    });
    REQUIRE(ap::Start(Install(fixture, server.Url())));
    EnterBound(BoundCarrier());
    REQUIRE(fake::WaitUntil([] {
      Tick();
      return Live().held.size() == 1;
    }));
    CHECK_EQ(Live().held.front().reason, ap::kUnknownItemReason);
    CHECK_EQ(game->grants, 0);
  }
  SUBCASE("a generated character holds a rig item") {
    const RuntimeFixture fixture;
    fake::Server server;
    AnswerWithSlotData(server, kGeneratedSlotData);
    server.WithRoom([](fake::Room& room) {
      GeneratedRoom(room);
      room.items = {Remote(0, 611001, ap::kRigConsumable)};
    });
    REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
    EnterBound(Carrier(kGeneratedSeed));
    REQUIRE(fake::WaitUntil([] {
      Tick();
      return Live().held.size() == 1;
    }));
    CHECK_EQ(Live().held.front().reason, ap::kUnknownItemReason);
    CHECK_EQ(game->grants, 0);
  }
  SUBCASE("a rig character without the rig setting reports no check") {
    const RuntimeFixture fixture;
    fake::Server server;
    server.WithRoom(RigRoom);
    test::Logged().clear();
    REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
    EnterBound(BoundCarrier());
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      return server.Count("LocationScouts") > 0;
    }));
    TakeAdd4();
    for (int tick = 0; tick < 40; ++tick) Tick();
    CHECK_EQ(server.Count("LocationChecks"), 0);
    // The mod reports nothing: the library would also drop an ID the room doesn't have.
    CHECK_FALSE(std::ranges::any_of(test::Logged(), [](const std::string& line) {
      return line.contains("check 611000") || line.contains("check 591001");
    }));
  }
}

TEST_CASE("an unbound character holding the generated check is told why the rig declines it") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom(RigRoom);
  server.Stop();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  auto record = cv::EncodeSaveRecord(kSlot, archipelago::SaveBinding::Create().Encode());
  REQUIRE(record);
  EnterBound(*record);
  for (int tick = 0; tick < 20; ++tick) Tick();
  TakeAdd4();
  for (int tick = 0; tick < 20; ++tick) Tick();
  const auto saved = Save();

  // The same character with the rig setting, in Vein's slot of the #19 room.
  ap::Stop();
  {
    std::ofstream config(fixture.root / "archipelago.cfg");
    config << "server=" << server.Url() << "\nslot=Vein\nchecks=delivery-rig\n";
    REQUIRE(config.good());
  }
  test::Logged().clear();
  server.Start();
  REQUIRE(ap::Start(saves));
  Reload(saved);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > 0 && server.OpenConnections() == 0;
  }));
  CHECK_FALSE(Live().Bound());
  CHECK(std::ranges::contains(test::Logged(),
                              std::string("error: Archipelago: this character holds a generated "
                                          "room's check and cannot bind to the delivery rig")));
}

TEST_CASE("an unbound character binds only to a generated room whose slot data it reads") {
  for (const bool compatible : {false, true}) {
    CAPTURE(compatible);
    const RuntimeFixture fixture;
    fake::Server server;
    AnswerWithSlotData(server,
                       compatible ? kGeneratedSlotData : fake::json{{"auto_use_regen_factors", 0}});
    server.WithRoom(GeneratedRoom);
    REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
    auto record = cv::EncodeSaveRecord(kSlot, archipelago::SaveBinding::Create().Encode());
    REQUIRE(record);
    EnterBound(*record);
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      (void)Save();
      return server.Count("Connect") > 0 &&
             (compatible ? Live().Bound() : server.OpenConnections() == 0);
    }));
    for (int tick = 0; tick < 20; ++tick) Tick();
    (void)Save();
    CHECK_EQ(Live().Bound(), compatible);
    if (compatible) CHECK_EQ(Live().seed, kGeneratedSeed);
  }
}

// --- The ground placements in a generated room (#109): Add4, UC4 and the locker Coin.

constexpr int64_t kUc4 = 611001;
constexpr int64_t kCoin = 611004;
const fake::json kExtraSlotData = {{"slot_data_version", 1},
                                   {"data_version", 2},
                                   {"goal", "oliver"},
                                   {"features", {{"extra_pickups", true}, {"oliver_seal", false}}}};

// The catalog's ground placements, all for Script, so no own-world item is given; the Coin is a
// location only with `extra_pickups` (apworld/codevein/__init__.py).
void GroundRoom(fake::Room& room, bool coin) {
  GeneratedRoom(room);
  room.locations[kAdd4] = {.item = kHeavyAxeItem, .receiver = 2};
  room.locations[kUc4] = {.item = kHeavyAxeItem, .receiver = 2};
  if (coin) room.locations[kCoin] = {.item = kHeavyAxeItem, .receiver = 2};
}

void Take(const char* actor) {
  test::OnGameThread([actor](ue::GameThread token) {
    cv::Emit(
        token,
        {.data = cv::PickupEvidence{
             .actor = actor, .level = "St02_Underpass_GameBP", .held = true, .persistent = true}});
  });
}

std::set<int64_t> Checked(fake::Server& server) {
  return server.WithRoom([](const fake::Room& room) { return room.checked; });
}

bool LoggedCheck(int64_t location) {
  const auto needle = std::format("check {}", location);
  return std::ranges::any_of(test::Logged(),
                             [&](const std::string& line) { return line.contains(needle); });
}

bool Connected(fake::Server& server) {
  return std::ranges::contains(test::Logged(),
                               std::string("info: Archipelago: connected as slot 1")) &&
         server.Count("LocationScouts") > 0;
}

TEST_CASE("field menu uses the bound slot when the development config names another player") {
  const RuntimeFixture fixture;
  fake::Server original;
  const auto endpoint = original.Url();
  original.Stop();
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  {
    std::ofstream config(fixture.root / "archipelago.cfg");
    config << "server=" << endpoint << "\nslot=Script\n";
    REQUIRE(config.good());
  }
  fake::Server replacement;
  replacement.WithRoom(GeneratedRoom);
  AnswerWithSlotData(replacement, kExtraSlotData);
  REQUIRE(ap::Start(saves));
  const auto record = Carrier(kGeneratedSeed);
  EnterBound(record);
  Tick();
  test::OnGameThread([&](ue::GameThread token) {
    const auto identity = ap::ReadMenuIdentity(token);
    const auto* shown = std::get_if<ap::BoundCharacter>(&identity);
    REQUIRE(shown != nullptr);
    REQUIRE(ap::RequestMenuConnection(token, *shown, replacement.Url(), ""));
  });
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return replacement.Count("Connect") != 0;
  }));
  const auto requests = replacement.Commands("Connect");
  REQUIRE(requests.size() == 1);
  CHECK_EQ(requests.front().at("name"), "Vein");
  CHECK(game->table == record);
}

TEST_CASE("field menu disconnects and changes endpoints for the displayed character only") {
  const RuntimeFixture fixture;
  fake::Server original;
  fake::Server other;
  for (auto* server : {&original, &other}) {
    server->WithRoom(GeneratedRoom);
    AnswerWithSlotData(*server, kExtraSlotData);
  }
  test::Logged().clear();
  REQUIRE(ap::Start(InstallGenerated(fixture, original.Url())));
  const auto carrier = Carrier(kGeneratedSeed);
  EnterBound(carrier);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(original);
  }));

  test::OnGameThread([&](ue::GameThread token) {
    const auto identity = ap::ReadMenuIdentity(token);
    const auto* bound = std::get_if<ap::BoundCharacter>(&identity);
    REQUIRE(bound != nullptr);
    auto shown = *bound;
    CHECK_EQ(ap::MenuServerStatus(token, shown), "Connected");
    SUBCASE("refused by the replacement endpoint") {
      other.SetHook({});
      other.WithRoom([](fake::Room& room) { room.slot_name = "Script"; });
      REQUIRE(ap::RequestMenuConnection(token, shown, other.Url(), ""));
      REQUIRE(fake::WaitUntil([&] {
        Tick();
        return std::ranges::contains(
            test::Logged(),
            std::string(
                "error: Archipelago: room refused the connection. Check your slot and password"));
      }));
      CHECK_EQ(ap::MenuServerStatus(token, shown), "Connection refused");
      CHECK_EQ(game->table, carrier);
    }
    SUBCASE("closing the socket leaves the character attached for an explicit reconnect") {
      REQUIRE(ap::RequestMenuDisconnect(token, shown));
      REQUIRE(fake::WaitUntil([&] {
        Tick();
        return original.OpenConnections() == 0 &&
               ap::MenuServerStatus(token, shown) == "Disconnected";
      }));
      REQUIRE(ap::CharacterReady(token));
      test::Logged().clear();
      REQUIRE(ap::RequestMenuConnection(token, shown, other.Url(), "menu-secret"));
      REQUIRE(fake::WaitUntil([&] {
        Tick();
        return Connected(other);
      }));
      CHECK_EQ(ap::MenuServerStatus(token, shown), "Connected");
      const auto requests = other.Commands("Connect");
      REQUIRE(requests.size() == 1);
      CHECK_EQ(requests.front().at("name"), "Vein");
      CHECK_EQ(requests.front().at("password"), "menu-secret");
      CHECK_EQ(original.Connections(), 1);
      CHECK_FALSE(std::ranges::any_of(
          test::Logged(), [](const std::string& line) { return line.contains("menu-secret"); }));
      CHECK_EQ(game->table, carrier);
    }
    SUBCASE("invalid endpoint or password") {
      CHECK_FALSE(ap::RequestMenuConnection(token, shown, "", ""));
      CHECK_FALSE(ap::RequestMenuConnection(token, shown, "ws://user@server", ""));
      CHECK_FALSE(ap::RequestMenuConnection(token, shown, other.Url(), "secret\nline"));
    }
    SUBCASE("stale or unsafe panel") {
      SUBCASE("busy session") { game->session_busy = true; }
      SUBCASE("different character in the same slot") { shown.save_id = "not-this-save"; }
      SUBCASE("different room") { shown.seed = "old"; }
      SUBCASE("different slot name") { shown.slot_name = "Script"; }
      SUBCASE("different slot number") { ++shown.slot; }
      CHECK_EQ(ap::MenuServerStatus(token, shown), "Unavailable");
      CHECK_FALSE(ap::RequestMenuDisconnect(token, shown));
      CHECK_FALSE(ap::RequestMenuConnection(token, shown, other.Url(), ""));
      CHECK_EQ(original.OpenConnections(), 1);
      CHECK_EQ(other.Connections(), 0);
    }
  });
}

// The award the AP layer gave cv/ for `actor` on the last tick; vanilla when it isn't listed.
cv::GroundAward Award(std::string_view actor) {
  const auto found = std::ranges::find(game->ground_rules, actor, &cv::GroundRule::actor);
  return found == game->ground_rules.end() ? cv::GroundAward::kVanilla : found->award;
}
std::u16string_view Reason(std::string_view actor) {
  const auto found = std::ranges::find(game->ground_rules, actor, &cv::GroundRule::actor);
  return found == game->ground_rules.end() ? std::u16string_view{} : found->reason;
}
constexpr std::string_view kAdd4Actor = "BP_FieldTriggerItem_Add4";
constexpr std::string_view kUc4Actor = "FieldTrigger_Item_UC4";
constexpr std::string_view kCoinActor = "FieldTrigger_Item_C11_12";

// A hot reload in the field: the module stops and starts with the host's state kept.
void HotReload(const fs::path& saves) {
  test::Jobs().clear();
  ap::Stop();
  REQUIRE(ap::Start(saves));
  for (int tick = 0; tick < 20; ++tick) Tick();
}

TEST_CASE("each ground placement reports its own check and an unrelated pickup stays vanilla") {
  const RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, kExtraSlotData);
  server.WithRoom([](fake::Room& room) { GroundRoom(room, true); });
  test::Logged().clear();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));

  Tick();
  // The enabled room replaces all three awards; the evidence is the persistent hold.
  CHECK_EQ(Award(kAdd4Actor), cv::GroundAward::kReplace);
  CHECK_EQ(Award(kUc4Actor), cv::GroundAward::kReplace);
  CHECK_EQ(Award(kCoinActor), cv::GroundAward::kReplace);

  // The Loss Shard (S) next to the Start Mistle, then UC4 before Add4: the same Awake MJ018 and
  // flag, two checks.
  Take("FieldTrigger_Item_C12");
  Take("FieldTrigger_Item_UC4");
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kUc4);
  }));
  CHECK_FALSE(Checked(server).contains(kAdd4));
  Take("FieldTrigger_Item_C11_12");
  Take("BP_FieldTriggerItem_Add4");
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).size() == 3;
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(Checked(server), std::set<int64_t>{kAdd4, kUc4, kCoin});
  CHECK_EQ(game->grants, 0);
}

TEST_CASE("a room without extra pickups drops the Coin's evidence and keeps the Awake checks") {
  const RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, kGeneratedSlotData);
  server.WithRoom([](fake::Room& room) { GroundRoom(room, false); });
  test::Logged().clear();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));

  Tick();
  // A disabled Coin keeps its vanilla award.
  CHECK_EQ(Award(kCoinActor), cv::GroundAward::kVanilla);
  CHECK_EQ(Award(kUc4Actor), cv::GroundAward::kReplace);
  Take("FieldTrigger_Item_C11_12");
  Take("FieldTrigger_Item_UC4");
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kUc4);
  }));
  // Neither the reconnect after a reload nor the next connection brings the Coin back.
  const auto connects = server.Count("Connect");
  HotReload(saves);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > connects;
  }));
  server.Drop();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > connects + 1;
  }));
  for (int tick = 0; tick < 40; ++tick) Tick();
  CHECK_EQ(Checked(server), std::set<int64_t>{kUc4});
  CHECK_FALSE(LoggedCheck(kCoin));
  CHECK_EQ(std::ranges::count(
               test::Logged(),
               std::string("info: Archipelago: the locker Coin is not a check in this room")),
           1);
}

TEST_CASE("an unknown Coin setting holds only the Coin, in the host, until its own room says") {
  const RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, kExtraSlotData);
  server.WithRoom([](fake::Room& room) { GroundRoom(room, true); });
  server.Stop();
  test::Logged().clear();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  // No connection this session: the room's settings are unknown.
  const auto first = Carrier(kGeneratedSeed);
  EnterBound(first);
  for (int tick = 0; tick < 20; ++tick) Tick();
  // An unknown setting refuses the Coin before the game can take it, and says why; the Awake
  // placements are checks in any generated room.
  CHECK_EQ(Award(kCoinActor), cv::GroundAward::kRefuse);
  CHECK(Reason(kCoinActor).contains(u"settings"));
  CHECK_EQ(Award(kAdd4Actor), cv::GroundAward::kReplace);
  CHECK_EQ(Award(kUc4Actor), cv::GroundAward::kReplace);
  Take("FieldTrigger_Item_C11_12");
  Take("FieldTrigger_Item_UC4");
  Take("BP_FieldTriggerItem_Add4");
  for (int tick = 0; tick < 20; ++tick) Tick();
  // The Coin waits without stalling the others, which the library's log keeps.
  CHECK(std::ranges::contains(test::Logged(),
                              std::string("info: Archipelago: check 611001 queued for reconnect")));
  CHECK(std::ranges::contains(test::Logged(),
                              std::string("info: Archipelago: check 611000 queued for reconnect")));
  CHECK_FALSE(LoggedCheck(kCoin));
  const auto saved = Save();

  // Two pending checks and the Coin's evidence over a hot reload.
  HotReload(saves);
  CHECK_FALSE(LoggedCheck(kCoin));

  // Another character of the same room connects first and never reports this one's Coin.
  Reload(Carrier(kGeneratedSeed));
  server.Start();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));
  for (int tick = 0; tick < 40; ++tick) Tick();
  CHECK_FALSE(LoggedCheck(kCoin));
  CHECK_FALSE(Checked(server).contains(kCoin));

  // Its own character, once its room's slot data enables the Coin.
  test::Logged().clear();
  Reload(saved);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).size() == 3;
  }));
  CHECK_EQ(Checked(server), std::set<int64_t>{kAdd4, kUc4, kCoin});
  CHECK(std::ranges::contains(test::Logged(),
                              std::string("info: Archipelago: sending check 611004")));
  Tick();
  CHECK_EQ(Award(kCoinActor), cv::GroundAward::kReplace);
}

TEST_CASE("a Coin taken after its room enabled it is logged offline and survives a reload") {
  const RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, kExtraSlotData);
  server.WithRoom([](fake::Room& room) { GroundRoom(room, true); });
  test::Logged().clear();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));
  server.Stop();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(test::Logged(), std::string("info: Archipelago: disconnected"));
  }));
  Take("FieldTrigger_Item_C11_12");
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(
        test::Logged(), std::string("info: Archipelago: check 611004 queued for reconnect"));
  }));

  // The reload forgets the setting; the check is already in the library's log.
  HotReload(saves);
  server.Start();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kCoin);
  }));
}

TEST_CASE("one generated seed's ground evidence never reaches another seed's room") {
  constexpr std::string_view kOtherSeed = "88888888888888888888";
  const RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, kExtraSlotData);
  server.WithRoom([&](fake::Room& room) {
    GroundRoom(room, true);
    room.seed = std::string(kOtherSeed);
  });
  server.Stop();
  test::Logged().clear();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  // A character of the first seed takes all three offline.
  EnterBound(Carrier(kGeneratedSeed));
  for (int tick = 0; tick < 20; ++tick) Tick();
  Take("FieldTrigger_Item_C11_12");
  Take("FieldTrigger_Item_UC4");
  Take("BP_FieldTriggerItem_Add4");
  for (int tick = 0; tick < 20; ++tick) Tick();

  // The other seed's room turns it away before Connect.
  server.Start();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(
        test::Logged(),
        std::string("error: Archipelago: this character belongs to a different room seed"));
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(server.Count("Connect"), 0);

  // That room's own character connects and reports none of the first one's placements.
  Reload(Carrier(kOtherSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));
  for (int tick = 0; tick < 40; ++tick) Tick();
  CHECK_EQ(server.Count("LocationChecks"), 0);
  CHECK(Checked(server).empty());
  CHECK_FALSE(LoggedCheck(kCoin));
}

// --- The outbound notice (research/pickup-ui.md, "Outbound notice").

constexpr std::string_view kOtherGame = "Other Game";
constexpr int64_t kBowItem = 610000;

// Script plays another game, which holds Add4's Hookshot and UC4's Bow.
void OutboundRoom(fake::Room& room) {
  GroundRoom(room, false);
  room.games[2] = std::string(kOtherGame);
  room.locations[kUc4] = {.item = kBowItem, .receiver = 2};
}

fake::json OtherGamePackage() {
  const fake::json package = {{"item_name_to_id", {{"Hookshot", kHeavyAxeItem}, {"Bow", kBowItem}}},
                              {"location_name_to_id", fake::json::object()},
                              {"checksum", "checksum-other"}};
  return fake::json::array(
      {{{"cmd", "DataPackage"}, {"data", {{"games", {{std::string(kOtherGame), package}}}}}}});
}

// Answers Connect as AnswerWithSlotData does, and the other game's package with its names unless
// `hold` is set, when the test sends it later.
void AnswerOutbound(fake::Server& server, const std::atomic<bool>& hold, bool drop_checks = false) {
  server.SetHook([&server, &hold, drop_checks](fake::Conn& conn, const fake::json& command) {
    const std::string cmd = command.value("cmd", "");
    if (cmd == "Connect") {
      conn.Send(ConnectedReply(server, kGeneratedSlotData));
      return true;
    }
    if (drop_checks && cmd == "LocationChecks") return true;
    if (cmd != "GetDataPackage" ||
        !std::ranges::contains(command.value("games", std::vector<std::string>{}), kOtherGame)) {
      return false;
    }
    if (!hold) conn.Send(OtherGamePackage());
    return true;
  });
}

void Settle() {
  for (int tick = 0; tick < 20; ++tick) Tick();
}

// Recreate the client without the host's pickup evidence. Only the files survive.
void RestartOutbound(RuntimeFixture& fixture, const fs::path& saves) {
  const auto saved = Save();
  test::OnGameThread([](ue::GameThread token) {
    game->field = false;
    cv::Emit(token, {.data = cv::SaveUnloaded{}});
    Tick();
  });
  test::Jobs().clear();
  ap::Stop();
  fixture.saved_state.clear();
  REQUIRE(ap::Start(saves));
  EnterBound(saved);
}

// A scout can reach disk before the data package. Wait for the complete pair.
bool CachedReward(const fs::path& saves, std::string_view seed, int64_t location,
                  std::string_view item, std::string_view recipient) {
  archipelago::LocationCache cache;
  const auto path = saves / "archipelago" / archipelago::LocationCache::FileName(seed, kSlot);
  if (!cache.Load(path, seed, kSlot)) return false;
  const auto contents = cache.Lookup(location);
  return contents && contents->item_name == item && contents->player_name == recipient;
}

// Observe the bounded output under the attachment lock, without a production reader.
ap::ChatFeed ChatSnapshot() {
  auto& state = ap::runtime::State();
  const std::scoped_lock lock(state.mutex);
  return state.chat;
}

template <typename T>
std::vector<T> ChatRows() {
  const auto snapshot = ChatSnapshot();
  std::vector<T> rows;
  for (const auto& entry : snapshot.Entries()) {
    if (const auto* value = std::get_if<T>(&entry)) rows.push_back(*value);
  }
  return rows;
}

// MultiServer 0.6.8 sends player speech separately from the formatted parts.
fake::json PlayerMessage(std::string_view message) {
  return {{"cmd", "PrintJSON"}, {"type", "Chat"},     {"team", 0},
          {"slot", 2},          {"message", message}, {"data", {{{"text", "unused-part"}}}}};
}

void ConnectChatRoom(const RuntimeFixture& fixture, fake::Server& server) {
  server.WithRoom(GeneratedRoom);
  AnswerWithSlotData(server, kGeneratedSlotData);
  test::Logged().clear();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));
}

TEST_CASE("chat handoff keeps filtered room traffic through reconnect and clears it on detach") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectChatRoom(fixture, server);

  auto other_team = PlayerMessage("another team");
  other_team["team"] = 1;
  auto send = PlayerMessage("unconfirmed");
  send["type"] = "ItemSend";
  server.Send(fake::json::array({PlayerMessage("\u034f!admin private-fixture"), other_team,
                                 PlayerMessage("password=private-fixture"), send,
                                 PlayerMessage("Sent Axe to Alice! 1/2")}));
  server.Give({Remote(0, 591002, kHeavyAxeItem)});
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(1);
  }));
  Settle();
  const auto speech = ChatRows<ap::PlayerChat>();
  CHECK_EQ(speech.size(), 1U);
  if (!speech.empty()) {
    CHECK_EQ(speech.front().slot, 2);
    CHECK_EQ(speech.front().message, "Sent Axe to Alice! 1/2");
  }
  CHECK(ChatRows<ap::OutboundRow>().empty());
  CHECK_FALSE(std::ranges::any_of(test::Logged(), [](const std::string& line) {
    return line.contains("private-fixture") || line.contains("unused-part");
  }));

  server.Drop();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::count(test::Logged(), "info: Archipelago: connected as slot 1") == 2;
  }));
  Settle();
  using Status = ap::ChatStatus;
  const std::vector<Status> expected{Status::kConnected, Status::kDisconnected, Status::kConnected};
  CHECK_EQ(ChatRows<Status>(), expected);
  CHECK_EQ(ChatRows<ap::PlayerChat>().size(), 1U);
  CHECK_EQ(game->grants, 1);

  const auto before = ChatSnapshot().Generation();
  Reload(Save());
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::count(test::Logged(), "info: Archipelago: connected as slot 1") == 3;
  }));
  Settle();
  CHECK_GT(ChatSnapshot().Generation(), before);
  CHECK_EQ(ChatRows<Status>(), std::vector<Status>{Status::kConnected});
  CHECK(ChatRows<ap::PlayerChat>().empty());
  CHECK(ChatRows<ap::CatchUpSummary>().empty());
  CHECK_EQ(game->grants, 1);
}

TEST_CASE("chat handoff retires unread speech before reattaching the same slot") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom(GeneratedRoom);
  server.SetHook([&](fake::Conn& conn, const fake::json& command) {
    if (command.value("cmd", "") != "Connect") return false;
    auto reply = ConnectedReply(server, kGeneratedSlotData);
    reply.push_back(PlayerMessage("old attachment"));
    conn.Send(reply);
    return true;
  });
  test::Logged().clear();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  const auto save = Carrier(kGeneratedSeed);
  EnterBound(save);
  // Stop at the handshake, before the job can dispatch the next packet.
  REQUIRE(fake::WaitUntil([] {
    if (test::Jobs().empty()) test::OnGameThread(&ap::OnTick);
    test::RunJobs(1);
    return std::ranges::contains(test::Logged(), "info: Archipelago: connected as slot 1");
  }));
  CHECK_EQ(ChatRows<ap::ChatStatus>().size(), 1U);
  CHECK(ChatRows<ap::PlayerChat>().empty());

  AnswerWithSlotData(server, kGeneratedSlotData);
  Reload(save);
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::count(test::Logged(), "info: Archipelago: connected as slot 1") == 2;
  }));
  server.Send(fake::json::array({PlayerMessage("new attachment")}));
  server.Give({Remote(0, 591002, kHeavyAxeItem)});
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(1);
  }));
  Settle();
  const auto speech = ChatRows<ap::PlayerChat>();
  REQUIRE_EQ(speech.size(), 1U);
  CHECK_EQ(speech.front().message, "new attachment");
}

TEST_CASE("chat handoff ignores a declined room and accepts the verified first bind") {
  for (const bool compatible : {false, true}) {
    CAPTURE(compatible);
    const RuntimeFixture fixture;
    fake::Server server;
    server.WithRoom(GeneratedRoom);
    server.SetHook([&server, compatible](fake::Conn& conn, const fake::json& command) {
      if (command.value("cmd", "") != "Connect") return false;
      auto reply = ConnectedReply(server, compatible ? kGeneratedSlotData : fake::json::object());
      reply.push_back(PlayerMessage("room speech"));
      conn.Send(reply);
      return true;
    });
    test::Logged().clear();
    REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
    const auto record = cv::EncodeSaveRecord(kSlot, archipelago::SaveBinding::Create().Encode());
    REQUIRE(record);
    EnterBound(*record);
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      return server.Count("Connect") > 0 &&
             (compatible ? Connected(server) && Live().Bound() : server.OpenConnections() == 0);
    }));
    Settle();
    CHECK_EQ(Live().Bound(), compatible);
    if (!compatible) {
      CHECK(ChatSnapshot().Entries().empty());
      continue;
    }
    CHECK_EQ(ChatRows<ap::ChatStatus>().size(), 1U);
    CHECK_EQ(ChatRows<ap::PlayerChat>().size(), 1U);
  }
}

TEST_CASE("chat handoff consumes two identical sends once each after names arrive") {
  const RuntimeFixture fixture;
  std::atomic<bool> hold = true;
  fake::Server server;
  AnswerOutbound(server, hold);
  server.WithRoom([](fake::Room& room) {
    OutboundRoom(room);
    room.locations[kUc4] = {.item = kHeavyAxeItem, .receiver = 2};
  });
  test::Logged().clear();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server) && server.Count("GetDataPackage") > 0;
  }));
  game->notice_time.emplace();
  Take("BP_FieldTriggerItem_Add4");
  Take("FieldTrigger_Item_UC4");
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    const auto checked = Checked(server);
    return checked.contains(kAdd4) && checked.contains(kUc4);
  }));
  CHECK(ChatRows<ap::OutboundRow>().empty());
  CHECK(game->notices.empty());

  hold = false;
  server.Send(OtherGamePackage());
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return game->notices.size() == 1;
  }));
  CHECK_EQ(ChatRows<ap::OutboundRow>().size(), 1U);
  *game->notice_time += std::chrono::seconds(3);
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return game->notices.size() == 2;
  }));
  *game->notice_time += std::chrono::seconds(3);
  Settle();
  const auto sends = ChatRows<ap::OutboundRow>();
  CHECK_EQ(sends.size(), 2U);
  for (const auto& row : sends) {
    CHECK_EQ(row.item, "Hookshot");
    CHECK_EQ(row.destination, "Sent to Script");
  }
  CHECK_EQ(game->notices.size(), 2U);
  CHECK_EQ(game->grants, 0);
}

TEST_CASE("chat handoff summarizes applied backlog once and distinguishes a held retry") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom([](fake::Room& room) {
    RigRoom(room);
    room.items = {Remote(0, 591002), Remote(1, 591003)};
  });
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  EnterBound(BoundCarrier());
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(2);
  }));
  const auto summaries = ChatRows<ap::CatchUpSummary>();
  CHECK_EQ(summaries.size(), 1U);
  if (!summaries.empty()) CHECK_EQ(summaries.front().applied, 2U);
  CHECK(ChatRows<ap::ChatDelivery>().empty());

  game->fail_grant = true;
  server.Give({Remote(2, 591004)});
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(3);
  }));
  REQUIRE_EQ(Live().held.size(), 1U);
  CHECK_EQ(ChatRows<ap::ChatDelivery>().size(), 1U);
  game->fail_grant = false;
  game->grant_ready = false;
  for (int tick = 0; tick < 60; ++tick) Tick();
  game->grant_ready = true;
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Live().held.empty();
  }));
  CHECK_EQ(Count(kConsumable), 3);
  CHECK_EQ(ChatRows<ap::CatchUpSummary>().size(), 1U);
  const auto reports = ChatRows<ap::ChatDelivery>();
  REQUIRE_EQ(reports.size(), 2U);
  CHECK_EQ(reports[0].item.index, 2);
  CHECK_EQ(reports[0].status, ap::DeliveryStatus::kNotGiven);
  CHECK_EQ(reports[1].item.index, 2);
  CHECK_EQ(reports[1].status, ap::DeliveryStatus::kApplied);
}

TEST_CASE("chat handoff publishes Found only after a successful repeated report") {
  std::atomic<bool> fail_record = true;
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom(RigRoom);
  test::Logged().clear();
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  {
    auto& state = ap::runtime::State();
    const std::scoped_lock lock(state.mutex);
    REQUIRE(state.client_config);
    using Access = archipelago::ClientTestAccess;
    // The pinned test factory returns an immovable Client by value. Construct it in place.
    // NOLINTNEXTLINE(modernize-make-unique,cppcoreguidelines-owning-memory) -- immovable Client
    state.client.reset(new archipelago::Client(
        Access::WithFaults(*state.client_config, [&](Access::Operation operation) {
          if (operation == Access::Operation::kRecordFoundGrant && fail_record.load()) {
            // std-exception: style -- Exercise the library's Found evidence allocation failure.
            throw std::bad_alloc{};
          }
        })));
  }
  EnterBound(BoundCarrier());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server) &&
           fs::exists(fixture.root / "SaveGames" / "archipelago" /
                      archipelago::LocationCache::FileName(ap::kRigSeed, ap::kRigSlot));
  }));
  server.Stop();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(test::Logged(), "info: Archipelago: disconnected");
  }));

  TakeAdd4();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Count(kOwnReward) == 1;
  }));
  Settle();
  CHECK(cv::IsInvalidatedSaveRecord(game->table));
  CHECK(ChatRows<ap::ChatDelivery>().empty());
  fail_record = false;
  REQUIRE(fake::WaitUntil([] {
    Tick();
    const auto binding = LiveBinding();
    return binding && binding->PickedUp(ap::kRigSlot, ap::kRigPickup);
  }));
  CHECK_EQ(ChatRows<ap::ChatDelivery>().size(), 1U);

  server.Start();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    (void)Save();
    return Applied(1);
  }));
  Settle();
  CHECK_EQ(game->grants, 1);
  CHECK(ChatRows<ap::CatchUpSummary>().empty());
  const auto reports = ChatRows<ap::ChatDelivery>();
  REQUIRE_EQ(reports.size(), 1U);
  CHECK_EQ(reports.front().item.location, ap::kRigPickup);
  CHECK_EQ(reports.front().status, ap::DeliveryStatus::kApplied);
}

TEST_CASE("a burst of confirmed sends waits for the field and preserves confirmation order") {
  const RuntimeFixture fixture;
  fake::Server server;
  const std::atomic<bool> hold = false;
  AnswerOutbound(server, hold);
  server.WithRoom(OutboundRoom);
  test::Logged().clear();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server) && CachedReward(saves, kGeneratedSeed, kUc4, "Bow", "Script") &&
           CachedReward(saves, kGeneratedSeed, kAdd4, "Hookshot", "Script");
  }));

  // Confirm in the opposite order to the placement table while a menu holds the HUD.
  game->grant_ready = false;
  server.WithRoom([](fake::Room& room) {
    room.items = {Remote(0, 591002, kHeavyAxeItem), Remote(1, 591003, kHeavyAxeItem)};
  });
  server.Send(fake::json::array({server.ReceivedItems(0)}));
  Take("FieldTrigger_Item_UC4");
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(test::Logged(),
                                 std::string("info: Archipelago: confirmed check 611001"));
  }));
  Take("BP_FieldTriggerItem_Add4");
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(test::Logged(),
                                 std::string("info: Archipelago: confirmed check 611000"));
  }));
  Settle();
  CHECK(game->notices.empty());

  CHECK_EQ(game->grants, 0);
  game->notice_time.emplace();
  game->grant_ready = true;
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return !game->notices.empty() && Applied(2);
  }));
  Settle();
  REQUIRE_EQ(game->notices, std::vector<std::string>{"Bow · Sent to Script"});

  CHECK_EQ(Count(kHeavyAxe), 2);
  SUBCASE("the single stock popup has time to finish before the next send") {
    *game->notice_time += std::chrono::milliseconds(2999);
    Settle();
    CHECK_EQ(game->notices.size(), 1);
    *game->notice_time += std::chrono::milliseconds(1);
    Settle();
    REQUIRE_EQ(game->notices.size(), 2);
    CHECK_EQ(game->notices.back(), "Hookshot · Sent to Script");
  }
  SUBCASE("detaching drops the waiting send") {
    Reload(Save());
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      return server.Count("Connect") >= 2 && Applied(2);
    }));
    *game->notice_time += std::chrono::seconds(4);
    Settle();
    CHECK_EQ(game->notices.size(), 1);
  }
  CHECK_EQ(game->grants, 2);
}

TEST_CASE("an outbound pickup waits for confirmation even with cached names") {
  RuntimeFixture fixture;
  fake::Server server;
  const std::atomic<bool> hold = false;
  AnswerOutbound(server, hold, true);
  server.WithRoom(OutboundRoom);
  test::Logged().clear();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server) && CachedReward(saves, kGeneratedSeed, kAdd4, "Hookshot", "Script");
  }));
  Settle();
  CHECK(game->notices.empty());

  const auto attempts = server.Count("LocationChecks");
  Take("BP_FieldTriggerItem_Add4");
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("LocationChecks") > attempts;
  }));
  Settle();
  CHECK(Checked(server).empty());
  CHECK(game->notices.empty());

  server.Stop();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(test::Logged(), std::string("info: Archipelago: disconnected"));
  }));
  Take("FieldTrigger_Item_UC4");
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return LoggedCheck(kUc4);
  }));
  Settle();
  CHECK(game->notices.empty());

  SUBCASE("the same client reconnects") {}
  SUBCASE("a cold restart reads the pending log") { RestartOutbound(fixture, saves); }
  AnswerOutbound(server, hold);
  server.Start();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kUc4) && game->notices.size() == 2;
  }));
  CHECK(Checked(server).contains(kAdd4));
  CHECK_EQ(std::ranges::count(game->notices, "Hookshot · Sent to Script"), 1);
  CHECK_EQ(std::ranges::count(game->notices, "Bow · Sent to Script"), 1);

  // With the confirmed log, a fresh client and an older save both stay silent.
  const auto connects = server.Count("Connect");
  RestartOutbound(fixture, saves);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > connects;
  }));
  Settle();
  CHECK_EQ(game->notices.size(), 2);
  Reload(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > connects + 1;
  }));
  Settle();
  test::Logged().clear();
  Take("BP_FieldTriggerItem_Add4");
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return LoggedCheck(kAdd4);
  }));
  Settle();
  CHECK_EQ(game->notices.size(), 2);
}

TEST_CASE("a check collected remotely before its first send stays silent on reconnect and replay") {
  RuntimeFixture fixture;
  fake::Server server;
  const std::atomic<bool> hold = false;
  AnswerOutbound(server, hold);
  server.WithRoom(OutboundRoom);
  server.Stop();
  test::Logged().clear();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  bool restart = false;
  SUBCASE("the bound character is offline") {
    EnterBound(Carrier(kGeneratedSeed));
    SUBCASE("the same attachment reconnects") {}
    SUBCASE("only the files survive") { restart = true; }
  }
  SUBCASE("the character has yet to bind") {
    const auto record = cv::EncodeSaveRecord(kSlot, archipelago::SaveBinding::Create().Encode());
    REQUIRE(record);
    EnterBound(*record);
    SUBCASE("the same attachment connects") {}
    SUBCASE("only the files survive") { restart = true; }
  }
  Settle();
  Take("FieldTrigger_Item_UC4");
  Take("BP_FieldTriggerItem_Add4");
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return LoggedCheck(kUc4) && LoggedCheck(kAdd4);
  }));
  CHECK(game->notices.empty());
  CHECK_EQ(server.Count("LocationChecks"), 0);

  // Only Add4 is still missing when the client can first report the two takes.
  server.WithRoom([](fake::Room& room) { room.checked.insert(kUc4); });
  if (restart) RestartOutbound(fixture, saves);
  server.Start();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Sent(server, kUc4) && Checked(server).contains(kAdd4) &&
           std::ranges::contains(game->notices, "Hookshot · Sent to Script");
  }));
  Settle();
  CHECK_EQ(game->notices, std::vector<std::string>{"Hookshot · Sent to Script"});

  // For an unbound character the server's initial checked list precedes binding.
  // The library can first confirm UC4 on the next connection.
  const auto reports = server.Count("LocationChecks");
  server.Drop();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("LocationChecks") > reports &&
           std::ranges::contains(test::Logged(),
                                 std::string("info: Archipelago: confirmed check 611001"));
  }));
  Settle();
  CHECK_EQ(game->notices, std::vector<std::string>{"Hookshot · Sent to Script"});
  CHECK_EQ(game->grants, 0);
}

TEST_CASE("an earlier handshake cannot announce a later offline pickup collected remotely") {
  const RuntimeFixture fixture;
  fake::Server server;
  const std::atomic<bool> hold = false;
  AnswerOutbound(server, hold);
  server.WithRoom(OutboundRoom);
  server.Stop();
  test::Logged().clear();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  EnterBound(Carrier(kGeneratedSeed));
  Settle();

  // No game ticks while the first connection opens and drops. Hold the next handshake
  // until the offline pickup has been logged. The first missing list is now stale.
  server.Start();
  REQUIRE(fake::WaitUntil([&] { return server.Count("LocationScouts") > 0; }));
  const auto connects = server.Count("Connect");
  server.SetHook(
      [](fake::Conn&, const fake::json& command) { return command.value("cmd", "") == "Connect"; });
  server.Drop();
  REQUIRE(fake::WaitUntil([&] { return server.Count("Connect") > connects; }));
  CHECK_FALSE(Connected(server));
  Take("FieldTrigger_Item_UC4");
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(
        test::Logged(), std::string("info: Archipelago: check 611001 queued for reconnect"));
  }));
  Settle();
  CHECK(game->notices.empty());

  server.WithRoom([](fake::Room& room) { room.checked.insert(kUc4); });
  AnswerOutbound(server, hold);
  server.Drop();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Sent(server, kUc4) && CachedReward(saves, kGeneratedSeed, kUc4, "Bow", "Script") &&
           std::ranges::contains(test::Logged(),
                                 std::string("info: Archipelago: confirmed check 611001"));
  }));
  Settle();
  CHECK(game->notices.empty());
}

TEST_CASE("an outbound pickup whose names are pending shows them once, at its confirmation") {
  const RuntimeFixture fixture;
  fake::Server server;
  std::atomic<bool> hold = true;
  AnswerOutbound(server, hold);
  server.WithRoom(OutboundRoom);
  test::Logged().clear();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server) && server.Count("GetDataPackage") > 0;
  }));

  Take("BP_FieldTriggerItem_Add4");
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kAdd4);
  }));
  Settle();
  // The library holds the confirmation for the names; no pending notice comes first.
  CHECK(game->notices.empty());

  SUBCASE("names arrive on the same connection") {
    hold = false;
    server.Send(OtherGamePackage());
  }
  SUBCASE("disconnect releases the only confirmation before names arrive") {
    server.Stop();
    REQUIRE(fake::WaitUntil([] {
      Tick();
      return std::ranges::contains(test::Logged(),
                                   std::string("info: Archipelago: confirmed check 611000"));
    }));
    CHECK(game->notices.empty());
    hold = false;
    server.Start();
  }
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return !game->notices.empty();
  }));
  Settle();
  CHECK_EQ(game->notices, std::vector<std::string>{"Hookshot · Sent to Script"});
}

TEST_CASE("a confirmed outbound pickup waits for the recipient and a quiet attached field") {
  const RuntimeFixture fixture;
  fake::Server server;
  const std::atomic<bool> hold = false;
  AnswerOutbound(server, hold);
  server.WithRoom([](fake::Room& room) {
    OutboundRoom(room);
    room.players[2].clear();
  });
  test::Logged().clear();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));
  Take("BP_FieldTriggerItem_Add4");
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(test::Logged(),
                                 std::string("info: Archipelago: confirmed check 611000"));
  }));
  for (int tick = 0; tick < 120; ++tick) Tick();
  CHECK(game->notices.empty());

  game->session_busy = true;
  server.WithRoom([](fake::Room& room) { room.players[2] = "Bartholomew_1234"; });
  server.Drop();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("LocationScouts") >= 2 &&
           CachedReward(saves, kGeneratedSeed, kAdd4, "Hookshot", "Bartholomew_1234");
  }));
  for (int tick = 0; tick < 120; ++tick) Tick();
  CHECK(game->notices.empty());
  game->session_busy = false;
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return !game->notices.empty();
  }));
  Settle();
  CHECK_EQ(game->notices, std::vector<std::string>{"Hookshot · Sent to Bartholomew_1234"});
  CHECK_EQ(game->grants, 0);
}

TEST_CASE("a character of another seed shows its own seed's contents, never the previous one's") {
  constexpr std::string_view kOtherSeed = "88888888888888888888";
  const RuntimeFixture fixture;
  fake::Server server;
  std::atomic<bool> hold = true;
  AnswerOutbound(server, hold);
  server.WithRoom(OutboundRoom);
  test::Logged().clear();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server) && server.Count("GetDataPackage") > 0;
  }));
  // The first seed's Add4, its names still pending: its notice waits.
  Take("BP_FieldTriggerItem_Add4");
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kAdd4);
  }));
  Settle();

  // The room is regenerated: Add4 now holds the Bow. That seed's own character takes it.
  hold = false;
  server.WithRoom([&](fake::Room& room) {
    room.seed = std::string(kOtherSeed);
    room.checked.clear();
    room.locations[kAdd4] = {.item = kBowItem, .receiver = 2};
  });
  server.Drop();
  test::Logged().clear();
  Reload(Carrier(kOtherSeed));
  // The second seed's own scout is cached, so Lookup answers for it.
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return CachedReward(saves, kOtherSeed, kAdd4, "Bow", "Script");
  }));
  Settle();
  CHECK(game->notices.empty());
  Take("BP_FieldTriggerItem_Add4");
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kAdd4) && !game->notices.empty();
  }));
  Settle();
  CHECK_EQ(game->notices, std::vector<std::string>{"Bow · Sent to Script"});
}

TEST_CASE("slot data the mod cannot read never resolves the Coin") {
  const RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, {{"auto_use_regen_factors", 0}});
  server.WithRoom([](fake::Room& room) { GroundRoom(room, true); });
  server.Stop();
  test::Logged().clear();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  EnterBound(Carrier(kGeneratedSeed));
  for (int tick = 0; tick < 20; ++tick) Tick();
  Take("FieldTrigger_Item_C11_12");
  server.Start();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > 0 && server.OpenConnections() == 0;
  }));
  for (int tick = 0; tick < 40; ++tick) Tick();
  CHECK_FALSE(LoggedCheck(kCoin));
  CHECK_FALSE(Checked(server).contains(kCoin));
  CHECK_EQ(Award(kCoinActor), cv::GroundAward::kRefuse);
  CHECK_FALSE(std::ranges::contains(
      test::Logged(),
      std::string("info: Archipelago: the locker Coin is not a check in this room")));
}

TEST_CASE("the rig reports only Add4 among the ground placements") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom(RigRoom);
  test::Logged().clear();
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  EnterBound(BoundCarrier());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("LocationScouts") > 0;
  }));
  // The rig's one check replaces Add4; UC4 and the Coin stay its vanilla controls.
  CHECK_EQ(Award(kAdd4Actor), cv::GroundAward::kReplace);
  CHECK_EQ(Award(kUc4Actor), cv::GroundAward::kVanilla);
  CHECK_EQ(Award(kCoinActor), cv::GroundAward::kVanilla);
  Take("FieldTrigger_Item_UC4");
  Take("FieldTrigger_Item_C11_12");
  TakeAdd4();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(ap::kRigPickup);
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(Checked(server), std::set<int64_t>{ap::kRigPickup});
  CHECK_FALSE(LoggedCheck(kUc4));
  CHECK_FALSE(LoggedCheck(kCoin));
}

// --- A busy session (a rescue signal, co-op, another player) stops AP effects (docs/scope.md,
// "Multiplayer"); the Archipelago socket stays connected.

TEST_CASE("a busy session holds deliveries without holding items, then resumes once quiet") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom([](fake::Room& room) {
    RigRoom(room);
    room.items = {Remote(0, 591002)};
  });
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  game->session_busy = true;
  EnterBound(BoundCarrier());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > 0;
  }));
  for (int tick = 0; tick < 50; ++tick) Tick();
  CHECK_EQ(game->grants, 0);
  const auto waiting = Live();
  CHECK_EQ(waiting.applied_count, 0);
  CHECK(waiting.held.empty());
  // The socket is the mod's own and stays up: nothing reconnected.
  CHECK_EQ(server.Count("Connect"), 1);

  game->session_busy = false;
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(1);
  }));
  CHECK_EQ(Count(kConsumable), 1);
}

TEST_CASE("a pickup in a busy session reports nothing until the session is quiet") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom(RigRoom);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  EnterBound(BoundCarrier());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > 0;
  }));
  game->session_busy = true;
  TakeAdd4();
  for (int tick = 0; tick < 50; ++tick) Tick();
  CHECK_FALSE(Sent(server, ap::kRigPickup));
  CHECK_EQ(game->grants, 0);

  game->session_busy = false;
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Sent(server, ap::kRigPickup);
  }));
  // The rig's own-world reward for the check arrives once. Given first from the cache, its receipt
  // is absorbed silently and reaches the binding with the next save, as in the offline case above.
  REQUIRE(fake::WaitUntil([] {
    Tick();
    (void)Save();
    return Applied(1);
  }));
  CHECK_EQ(Count(kOwnReward), 1);
}

// How many times the server was told of `location`.
std::ptrdiff_t Reports(const fake::Server& server, int64_t location) {
  return std::ranges::count_if(server.Commands("LocationChecks"), [&](const fake::json& command) {
    return std::ranges::contains(command["locations"], fake::json(location));
  });
}

// How many log lines say the library took the check of `location` (ap/check_recovery.cc's).
std::ptrdiff_t CheckLines(int64_t location) {
  const auto sending = std::format("info: Archipelago: sending check {}", location);
  const auto queued = std::format("info: Archipelago: check {} queued for reconnect", location);
  return std::ranges::count_if(
      test::Logged(), [&](const std::string& line) { return line == sending || line == queued; });
}

// Supply typed events at the existing dispatch boundary. A real socket cannot replay an
// older connection ID on demand. Leave the actual client and its attachment intact.
void DispatchChatEvents(std::vector<archipelago::Event> events) {
  {
    auto& state = ap::runtime::State();
    const std::scoped_lock lock(state.mutex);
    REQUIRE(state.events.empty());
    state.events = std::move(events);
  }
  Tick();
}

archipelago::event::Connected Handshake(uint64_t id) {
  archipelago::event::Connected event;
  event.team = 0;
  event.slot = 1;
  event.seed = kGeneratedSeed;
  event.slot_data = kGeneratedSlotData.dump();
  event.connection_id = id;
  return event;
}

archipelago::event::PrintJSON RoomSpeech(std::string_view message) {
  archipelago::event::PrintJSON print;
  print.type = "Chat";
  print.team = 0;
  print.slot = 2;
  print.message = message;
  return print;
}

TEST_CASE("chat handoff retires stale handshakes and accepts reused IDs only in a new client") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom(GeneratedRoom);
  AnswerWithSlotData(server, kGeneratedSlotData);
  test::Logged().clear();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));

  DispatchChatEvents({Handshake(10), RoomSpeech("accepted"), Handshake(9), RoomSpeech("old"),
                      Handshake(10), RoomSpeech("replayed")});
  const auto first = ChatRows<ap::PlayerChat>();
  CHECK_EQ(first.size(), 1U);
  if (!first.empty()) CHECK_EQ(first.front().message, "accepted");

  const auto saved = Save();
  test::Jobs().clear();
  ap::Stop();
  CHECK(ChatSnapshot().Entries().empty());
  test::Logged().clear();
  REQUIRE(ap::Start(saves));
  EnterBound(saved);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));
  DispatchChatEvents({RoomSpeech("new client")});
  const auto next = ChatRows<ap::PlayerChat>();
  REQUIRE_EQ(next.size(), 1U);
  CHECK_EQ(next.front().message, "new client");
}

TEST_CASE("chat handoff closes unsafe and refused routes even when output is suppressed") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectChatRoom(fixture, server);

  game->session_busy = true;
  DispatchChatEvents({Handshake(6), RoomSpeech("busy")});
  game->session_busy = false;
  DispatchChatEvents({RoomSpeech("still closed"), Handshake(5), RoomSpeech("late")});
  auto wrong = Handshake(8);
  wrong.seed = "wrong seed";
  DispatchChatEvents({Handshake(7), RoomSpeech("safe"), wrong, RoomSpeech("wrong")});
  DispatchChatEvents(
      {Handshake(9), archipelago::event::Refused{{"private-fixture"}}, RoomSpeech("refused")});
  DispatchChatEvents({Handshake(10)});
  game->session_busy = true;
  DispatchChatEvents({archipelago::event::Disconnected{}});
  game->session_busy = false;
  DispatchChatEvents({RoomSpeech("disconnected"), Handshake(11), RoomSpeech("again")});
  CHECK_FALSE(std::ranges::contains(ChatRows<ap::ChatStatus>(), ap::ChatStatus::kRefused));
  const auto speech = ChatRows<ap::PlayerChat>();
  REQUIRE_EQ(speech.size(), 2U);
  CHECK_EQ(speech[0].message, "safe");
  CHECK_EQ(speech[1].message, "again");
}

TEST_CASE("chat handoff rejects a buffered handshake after a local connection change") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectChatRoom(fixture, server);
  const auto generation = ChatSnapshot().Generation();
  {
    auto& state = ap::runtime::State();
    const std::scoped_lock lock(state.mutex);
    REQUIRE(state.events.empty());
    state.events = {RoomSpeech("old"), Handshake(2), RoomSpeech("retired")};
  }
  test::OnGameThread([&](ue::GameThread token) {
    const auto identity = ap::ReadMenuIdentity(token);
    const auto* bound = std::get_if<ap::BoundCharacter>(&identity);
    REQUIRE(bound != nullptr);
    REQUIRE(ap::RequestMenuDisconnect(token, *bound));
  });
  Tick();
  CHECK(ChatRows<ap::PlayerChat>().empty());
  CHECK_EQ(ChatSnapshot().Generation(), generation);
}

// A RoomUpdate following the prints is an I/O barrier. Wait on the client's existing
// remote-check view without running the game thread or draining its events.
void BufferChat(fake::Server& server, fake::json packets, int64_t marker) {
  packets.push_back({{"cmd", "RoomUpdate"}, {"checked_locations", {marker}}});
  server.Send(packets);
  REQUIRE(fake::WaitUntil([&] {
    auto& state = ap::runtime::State();
    const std::scoped_lock lock(state.mutex);
    return state.client->Collected(marker);
  }));
}

TEST_CASE("chat handoff keeps history across silent travel and skips the first regular batch") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectChatRoom(fixture, server);
  DispatchChatEvents({RoomSpeech("before travel")});
  REQUIRE_EQ(ChatRows<ap::PlayerChat>().size(), 1U);
  const auto generation = ChatSnapshot().Generation();

  // No queued event job can see this transition. Only OnTick observes the field exit.
  REQUIRE(test::Jobs().empty());
  game->field = false;
  Tick();
  BufferChat(server, fake::json::array({PlayerMessage("unattributed")}), kAdd4);
  game->field = true;
  Tick();  // First regular poll after the silent tick.
  CHECK_EQ(ChatRows<ap::PlayerChat>().size(), 1U);

  Tick();  // The discard batch has finished.
  DispatchChatEvents({Handshake(2), RoomSpeech("after travel")});
  Settle();
  CHECK_EQ(ChatSnapshot().Generation(), generation);
  CHECK_EQ(server.Count("Connect"), 1U);
  const auto speech = ChatRows<ap::PlayerChat>();
  REQUIRE_EQ(speech.size(), 2U);
  CHECK_EQ(speech[0].message, "before travel");
  CHECK_EQ(speech[1].message, "after travel");
}

TEST_CASE("chat recovery discards both travel buffers and resumes on the same connection") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectChatRoom(fixture, server);
  Settle();
  const auto generation = ChatSnapshot().Generation();
  BufferChat(server, fake::json::array({PlayerMessage("before"), PlayerMessage("pending")}), kAdd4);
  test::OnGameThread(&ap::OnTick);
  while (!test::Jobs().empty() && ChatRows<ap::PlayerChat>().empty()) test::RunJobs(1);
  REQUIRE_EQ(ChatRows<ap::PlayerChat>().size(), 1U);
  REQUIRE_FALSE(test::Jobs().empty());

  game->field = false;
  Tick();
  BufferChat(
      server,
      fake::json::array({PlayerMessage("during"), PlayerMessage("password=private-fixture")}),
      kUc4);
  Tick();
  game->field = true;
  Settle();
  CHECK_EQ(ChatRows<ap::PlayerChat>().size(), 1U);

  BufferChat(server, fake::json::array({PlayerMessage("back")}), kCoin);
  Settle();
  CHECK_EQ(ChatSnapshot().Generation(), generation);
  CHECK_EQ(server.Count("Connect"), 1U);
  CHECK_EQ(server.Count("Say"), 0U);
  CHECK_EQ(server.Count("LocationChecks"), 0U);
  CHECK_EQ(game->grants, 0);
  CHECK_FALSE(std::ranges::any_of(test::Logged(), [](const std::string& line) {
    return line.contains("private-fixture") || line.contains("unused-part");
  }));
  const auto speech = ChatRows<ap::PlayerChat>();
  REQUIRE_EQ(speech.size(), 2U);
  CHECK_EQ(speech[0].message, "before");
  CHECK_EQ(speech[1].message, "back");
}

TEST_CASE("chat recovery cannot revive a route invalidated during the return") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectChatRoom(fixture, server);
  Settle();
  game->field = false;
  Tick();
  BufferChat(server, fake::json::array({PlayerMessage("travel")}), kAdd4);
  game->field = true;
  SUBCASE("changed character") { game->slot = kSlot + 1; }
  SUBCASE("busy session") { game->session_busy = true; }
  SUBCASE("local disconnect") {
    test::OnGameThread([](ue::GameThread token) {
      const auto identity = ap::ReadMenuIdentity(token);
      const auto* bound = std::get_if<ap::BoundCharacter>(&identity);
      REQUIRE(bound != nullptr);
      REQUIRE(ap::RequestMenuDisconnect(token, *bound));
    });
  }
  Settle();
  game->session_busy = false;
  game->slot = kSlot;
  Settle();
  DispatchChatEvents({RoomSpeech("retired")});
  CHECK(ChatRows<ap::PlayerChat>().empty());
  CHECK_EQ(game->grants, 0);
}

TEST_CASE("chat recovery drops unread speech when the socket closes before dispatch") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectChatRoom(fixture, server);
  Settle();
  BufferChat(server, fake::json::array({PlayerMessage("retiring")}), kAdd4);
  server.Stop();
  REQUIRE(fake::WaitUntil([] {
    auto& state = ap::runtime::State();
    const std::scoped_lock lock(state.mutex);
    return state.client->State() != archipelago::ConnectionState::kConnected;
  }));
  Settle();
  CHECK(ChatRows<ap::PlayerChat>().empty());
  CHECK_EQ(game->grants, 0);
}

TEST_CASE("chat recovery skips a return handshake's prints and repeats the boundary on travel") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectChatRoom(fixture, server);
  Settle();
  game->field = false;
  Tick();
  server.SetHook([&](fake::Conn& conn, const fake::json& command) {
    if (command.value("cmd", "") != "Connect") return false;
    auto reply = ConnectedReply(server, kGeneratedSlotData);
    reply.push_back(PlayerMessage("handshake backlog"));
    reply.push_back({{"cmd", "RoomUpdate"}, {"checked_locations", {kAdd4}}});
    conn.Send(reply);
    return true;
  });
  server.Drop();
  REQUIRE(fake::WaitUntil([&] {
    auto& state = ap::runtime::State();
    const std::scoped_lock lock(state.mutex);
    return state.client->Collected(kAdd4);
  }));
  game->field = true;
  Settle();
  CHECK(ChatRows<ap::PlayerChat>().empty());
  BufferChat(server, fake::json::array({PlayerMessage("between")}), kUc4);
  Settle();
  game->field = false;
  Tick();
  Tick();
  BufferChat(server, fake::json::array({PlayerMessage("second backlog")}), kCoin);
  game->field = true;
  Settle();
  DispatchChatEvents({RoomSpeech("after both")});
  const auto speech = ChatRows<ap::PlayerChat>();
  REQUIRE_EQ(speech.size(), 2U);
  CHECK_EQ(speech[0].message, "between");
  CHECK_EQ(speech[1].message, "after both");
  CHECK_EQ(server.Count("Connect"), 2U);
}

TEST_CASE("chat recovery leaves the return poll pending across a confirmation batch") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectChatRoom(fixture, server);
  Settle();
  game->field = false;
  Tick();
  {
    auto& state = ap::runtime::State();
    const std::scoped_lock lock(state.mutex);
    state.confirmation_events.push_back({.events = {Handshake(2), RoomSpeech("confirmation")},
                                         .reported = 0,
                                         .diagnostic = ap::runtime::BindingDiagnostic::kDefault,
                                         .chat_request = state.chat_request});
  }
  BufferChat(server, fake::json::array({PlayerMessage("pending")}), kAdd4);
  game->field = true;
  Tick();
  Tick();
  CHECK(ChatRows<ap::PlayerChat>().empty());
  BufferChat(server, fake::json::array({PlayerMessage("fresh")}), kUc4);
  Settle();
  const auto speech = ChatRows<ap::PlayerChat>();
  REQUIRE_EQ(speech.size(), 1U);
  CHECK_EQ(speech.front().message, "fresh");
}

std::span<const ap::ChatLine> ShowChat(ap::ChatHud& hud, int seconds) {
  std::span<const ap::ChatLine> lines;
  test::OnGameThread([&](ue::GameThread token) {
    lines = hud.UpdateAttached(token, ap::ChatSurface::kClear,
                               ap::ChatFeed::Clock::time_point{} + std::chrono::seconds(seconds));
  });
  return lines;
}

TEST_CASE("chat recovery never gives earlier speech the next endpoint's reused player name") {
  const RuntimeFixture fixture;
  fake::Server first;
  fake::Server second;
  ConnectChatRoom(fixture, first);
  second.WithRoom([](fake::Room& room) {
    GeneratedRoom(room);
    room.players[2] = "Alice";
  });
  AnswerWithSlotData(second, kGeneratedSlotData);
  DispatchChatEvents({RoomSpeech("earlier")});
  ap::ChatHud hud;
  test::Logged().clear();
  test::OnGameThread([&](ue::GameThread token) {
    const auto identity = ap::ReadMenuIdentity(token);
    const auto* bound = std::get_if<ap::BoundCharacter>(&identity);
    REQUIRE(bound != nullptr);
    REQUIRE(ap::RequestMenuConnection(token, *bound, second.Url(), ""));
  });
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(second);
  }));
  Settle();
  const auto old = ShowChat(hud, 0);
  REQUIRE(
      std::ranges::any_of(old, [](const auto& line) { return line.text == u"Player: earlier"; }));
  DispatchChatEvents({RoomSpeech("later")});
  const auto current = ShowChat(hud, 1);
  REQUIRE_FALSE(current.empty());
  CHECK(current.back().text == u"Alice: later");
}

TEST_CASE("chat recovery uses each hint owner's game and withholds unsafe and ambiguous labels") {
  const RuntimeFixture fixture;
  const std::atomic<bool> hold{true};
  fake::Server server;
  server.WithRoom([](fake::Room& room) {
    OutboundRoom(room);
    room.players[2] = "password=private-fixture";
  });
  AnswerOutbound(server, hold);
  test::Logged().clear();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server) && server.Count("GetDataPackage") > 0;
  }));
  auto package = OtherGamePackage();
  auto& games = package[0]["data"]["games"];
  games["Code Vein"] = {{"item_name_to_id", {{"Heavy Axe", kHeavyAxeItem}}},
                        {"location_name_to_id", {{"Home", kAdd4}}},
                        {"checksum", "cv-test"}};
  games[std::string(kOtherGame)]["location_name_to_id"] = {{"Peak", kAdd4}};
  server.Send(package);
  REQUIRE(fake::WaitUntil([] {
    auto& state = ap::runtime::State();
    const std::scoped_lock lock(state.mutex);
    return state.client->LocationName(kAdd4, std::string(kOtherGame)) == "Peak" &&
           state.client->ItemName(kHeavyAxeItem) == "Heavy Axe";
  }));
  auto hint = RoomSpeech("private-fixture");
  hint.type = "Hint";
  hint.receiving = 1;
  hint.found = false;
  hint.item = Remote(-1, kAdd4, kHeavyAxeItem);
  ap::ChatHud hud;
  DispatchChatEvents({RoomSpeech("hello"), hint});
  const auto known = ShowChat(hud, 0);
  REQUIRE_EQ(known.size(), 3U);
  CHECK(known[1].text == u"Player: hello");
  CHECK(known[2].text == u"Hint: Heavy Axe for you at Peak in another world");

  hint.item->player = 1;
  hint.receiving = 99;
  DispatchChatEvents({hint});
  const auto unknown = ShowChat(hud, 1);
  REQUIRE_FALSE(unknown.empty());
  CHECK(unknown.back().text == u"Hint: an item for another player at Home in your world");
  server.Give({Remote(0, 591002, kHeavyAxeItem)});
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(1);
  }));
  // The library treats the first list (index zero) as catch-up. Only the
  // following live receipt has an individual item caption.
  const auto backlog = ShowChat(hud, 2);
  REQUIRE_FALSE(backlog.empty());
  CHECK(backlog.back().text == u"Caught up: 1 applied");
  CHECK_EQ(game->grants, 1);
  server.Give({Remote(1, 591003, kHeavyAxeItem)});
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(2);
  }));
  const auto delivery = ShowChat(hud, 3);
  REQUIRE_FALSE(delivery.empty());
  CHECK(delivery.back().text == u"Received Heavy Axe");
  CHECK_EQ(game->grants, 2);
  CHECK_FALSE(std::ranges::any_of(
      test::Logged(), [](const std::string& line) { return line.contains("private-fixture"); }));
}

TEST_CASE("chat recovery resolves a late foreign hint in place from the bound client") {
  const RuntimeFixture fixture;
  std::atomic<bool> hold{true};
  fake::Server server;
  server.WithRoom(OutboundRoom);
  AnswerOutbound(server, hold);
  test::Logged().clear();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server) && server.Count("GetDataPackage") > 0;
  }));
  auto hint = PlayerMessage("private-fixture");
  hint["type"] = "Hint";
  hint["receiving"] = 2;
  hint["item"] = {{"player", 1}, {"location", kAdd4}, {"item", kHeavyAxeItem}, {"flags", 1}};
  hint["found"] = false;
  BufferChat(server, fake::json::array({PlayerMessage("hello"), hint}), kUc4);
  Settle();
  auto& state = ap::runtime::State();
  ap::ChatHud hud;
  {
    const std::scoped_lock lock(state.mutex);
    REQUIRE_EQ(state.client->PlayerName(2), "Script");
    REQUIRE_EQ(state.client->PlayerGame(2), kOtherGame);
    REQUIRE_FALSE(state.client->ItemName(kHeavyAxeItem, std::string(kOtherGame)));
  }
  const auto before = ShowChat(hud, 0);
  REQUIRE_EQ(before.size(), 3U);
  CHECK(before[1].text == u"Script: hello");
  CHECK(before[2].text.contains(u"Script"));
  CHECK_FALSE(before[2].text.contains(u"610001"));
  CHECK_FALSE(before[2].text.contains(u"private-fixture"));
  CHECK_FALSE(before[2].text.contains(u"unused-part"));
  CHECK_EQ(ShowChat(hud, 7).back().opacity, 0.5F);
  hold = false;
  server.Send(OtherGamePackage());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    const std::scoped_lock lock(state.mutex);
    return state.client->ItemName(kHeavyAxeItem, std::string(kOtherGame)) == "Hookshot";
  }));
  const auto after = ShowChat(hud, 7);
  REQUIRE_EQ(after.size(), 3U);
  CHECK(after[2].text.contains(u"Hookshot"));
  CHECK(after[2].text.contains(u"Script"));
  CHECK_EQ(after[2].opacity, 0.5F);
  CHECK(ShowChat(hud, 8).empty());
  CHECK_EQ(ChatRows<ap::ChatHint>().size(), 1U);
  CHECK_EQ(server.Count("LocationChecks"), 0U);
  CHECK_EQ(game->grants, 0);
}

TEST_CASE("chat handoff clears immediately when an unsafe pickup defers departure") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom(RigRoom);
  test::Logged().clear();
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  EnterBound(BoundCarrier());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));
  CHECK_EQ(ChatRows<ap::ChatStatus>().size(), 1U);
  game->session_busy = true;
  TakeAdd4();
  test::OnGameThread([](ue::GameThread token) {
    game->field = false;
    game->title = true;
    cv::Emit(token, {.data = cv::SaveUnloaded{}});
  });
  CHECK(ChatSnapshot().Entries().empty());
  Tick();
  CHECK(ChatSnapshot().Entries().empty());
  CHECK_EQ(Reports(server, ap::kRigPickup), 0);
}

TEST_CASE("chat handoff consumes a resolved send once even when the field notice fails") {
  const RuntimeFixture fixture;
  const std::atomic<bool> hold = false;
  fake::Server server;
  AnswerOutbound(server, hold);
  server.WithRoom(OutboundRoom);
  test::Logged().clear();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server) && CachedReward(saves, kGeneratedSeed, kAdd4, "Hookshot", "Script");
  }));

  game->fail_next_notice = true;
  Take("BP_FieldTriggerItem_Add4");
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return !game->fail_next_notice;
  }));
  CHECK_EQ(ChatRows<ap::OutboundRow>().size(), 1U);
  DispatchChatEvents({archipelago::event::CheckConfirmed{.location = kAdd4, .contents = {}}});
  Settle();
  CHECK_EQ(Reports(server, kAdd4), 1);
  CHECK_EQ(CheckLines(kAdd4), 1);
  CHECK_EQ(game->grants, 0);
  CHECK(game->notices.empty());
  const auto sends = ChatRows<ap::OutboundRow>();
  REQUIRE_EQ(sends.size(), 1U);
  CHECK_EQ(sends.front().item, "Hookshot");
  CHECK_EQ(sends.front().destination, "Sent to Script");
}

// The module's stop as OnShutdown runs it: the game thread's part, then the rest.
void StopMod() {
  // The engine has ticked in a world where a character has a pending check.
  test::SetTick(1);
  ap::FinishChecks();
  test::SetTick(0);
  ap::Stop();
}

// A busy session, or one whose mode the mod can't read: either is unsafe.
void MakeUnsafe(bool unknown) {
  game->session_busy = !unknown;
  game->offline_known = !unknown;
}

void MakeQuiet() {
  game->session_busy = false;
  game->offline_known = true;
}

void ToTitle() {
  test::OnGameThread([](ue::GameThread token) {
    game->field = false;
    game->title = true;
    cv::Emit(token,
             {.data = cv::SaveUnloaded{.via = "ToTitle_FromFieldAsHost_ViaQuitGameNormaly"}});
  });
  for (int tick = 0; tick < 50; ++tick) Tick();
}

// Takes Add4 in a busy session, then leaves the session unsafe as `unknown` says, and checks
// nothing was reported.
void TakeAdd4Unsafe(const fake::Server& server, bool unknown) {
  game->session_busy = true;
  TakeAdd4();
  for (int tick = 0; tick < 20; ++tick) Tick();
  MakeUnsafe(unknown);
  for (int tick = 0; tick < 5; ++tick) Tick();
  CHECK_EQ(Reports(server, ap::kRigPickup), 0);
}

// Another save, then the character again: only the character's own return reports, once.
void ReportsOnlyOnReturn(fake::Server& server, const cv::SaveRecord& carrier) {
  const auto connects = server.Count("Connect");
  EnterBound(BoundCarrier());
  // Connected for the other save, so a report of its own would reach the server.
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > connects;
  }));
  for (int tick = 0; tick < 50; ++tick) Tick();
  CHECK_EQ(Reports(server, ap::kRigPickup), 0);
  ToTitle();

  EnterBound(carrier);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Reports(server, ap::kRigPickup) > 0;
  }));
  for (int tick = 0; tick < 50; ++tick) Tick();
  CHECK_EQ(Reports(server, ap::kRigPickup), 1);
}

TEST_CASE("a check pending in an unsafe session leaves with its character and reports on return") {
  bool unknown = false;
  SUBCASE("busy") {}
  SUBCASE("unknown") { unknown = true; }
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom(RigRoom);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  const auto carrier = BoundCarrier();
  EnterBound(carrier);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > 0;
  }));
  TakeAdd4Unsafe(server, unknown);

  // The character leaves for the title while the session is unsafe, and detaches.
  ToTitle();
  CHECK_EQ(Reports(server, ap::kRigPickup), 0);
  MakeQuiet();
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(Reports(server, ap::kRigPickup), 0);

  ReportsOnlyOnReturn(server, carrier);
}

TEST_CASE("a stop in an unsafe session reports nothing and the next start reports on return") {
  bool unknown = false;
  SUBCASE("busy") {}
  SUBCASE("unknown") { unknown = true; }
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom(RigRoom);
  const auto saves = Install(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  const auto carrier = BoundCarrier();
  EnterBound(carrier);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > 0;
  }));
  TakeAdd4Unsafe(server, unknown);

  // A hot reload's stop runs off the game thread and can't read the session.
  test::Jobs().clear();
  test::Logged().clear();
  StopMod();
  CHECK_EQ(CheckLines(ap::kRigPickup), 0);
  CHECK_EQ(Reports(server, ap::kRigPickup), 0);
  MakeQuiet();
  REQUIRE(ap::Start(saves));
  ToTitle();
  CHECK_EQ(Reports(server, ap::kRigPickup), 0);

  ReportsOnlyOnReturn(server, carrier);
}

TEST_CASE("a stop in a quiet session still reports the pending check once") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom(RigRoom);
  const auto saves = Install(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  EnterBound(BoundCarrier());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > 0;
  }));
  // Taken, then stopped before the pickup job reports it.
  TakeAdd4();
  test::Jobs().clear();
  test::Logged().clear();
  StopMod();
  // The library takes the check, for the connection or its log (SPEC Part 1).
  CHECK_EQ(CheckLines(ap::kRigPickup), 1);
}

TEST_CASE("a session that turns unsafe after a quiet pickup, before the stop, reports nothing") {
  bool unknown = false;
  SUBCASE("busy") {}
  SUBCASE("unknown") { unknown = true; }
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom(RigRoom);
  const auto saves = Install(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  const auto carrier = BoundCarrier();
  EnterBound(carrier);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > 0;
  }));
  // Taken while quiet, then unsafe before any pickup job runs, and stopped.
  TakeAdd4();
  test::Jobs().clear();
  MakeUnsafe(unknown);
  test::Logged().clear();
  StopMod();
  CHECK_EQ(CheckLines(ap::kRigPickup), 0);
  CHECK_EQ(Reports(server, ap::kRigPickup), 0);

  MakeQuiet();
  REQUIRE(ap::Start(saves));
  ToTitle();
  CHECK_EQ(Reports(server, ap::kRigPickup), 0);
  ReportsOnlyOnReturn(server, carrier);
}

TEST_CASE(
    "a departure finished at shutdown is reported once, even if a tick runs before the stop") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom(RigRoom);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  EnterBound(BoundCarrier());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > 0;
  }));
  // Taken, then the character leaves for the title before any pickup job runs.
  TakeAdd4();
  test::OnGameThread([](ue::GameThread token) {
    game->field = false;
    game->title = true;
    cv::Emit(token,
             {.data = cv::SaveUnloaded{.via = "ToTitle_FromFieldAsHost_ViaQuitGameNormaly"}});
  });
  test::Jobs().clear();
  test::Logged().clear();
  test::SetTick(1);
  ap::FinishChecks();
  test::SetTick(0);
  // The game thread ticks on until the stop closes its queue.
  for (int tick = 0; tick < 5; ++tick) Tick();
  test::Jobs().clear();
  ap::Stop();
  CHECK_EQ(CheckLines(ap::kRigPickup), 1);
}

TEST_CASE("ground awards stay vanilla without a config, outside the field and without a binding") {
  {
    const RuntimeFixture fixture;
    const auto saves = fixture.root / "SaveGames";
    REQUIRE(fs::create_directories(saves));
    REQUIRE(ap::Start(saves));  // no archipelago.cfg
    EnterBound(Carrier(kGeneratedSeed));
    for (int tick = 0; tick < 5; ++tick) Tick();
    CHECK_EQ(Award(kAdd4Actor), cv::GroundAward::kVanilla);
    CHECK_EQ(Award(kCoinActor), cv::GroundAward::kVanilla);
  }

  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom([](fake::Room& room) { GroundRoom(room, true); });
  server.Stop();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  // A character created without the mod: the game's own play.
  EnterBound(cv::SaveRecord{});
  for (int tick = 0; tick < 5; ++tick) Tick();
  CHECK_EQ(Award(kAdd4Actor), cv::GroundAward::kVanilla);

  // A bound character's rules end with the field.
  Reload(Carrier(kGeneratedSeed));
  for (int tick = 0; tick < 5; ++tick) Tick();
  REQUIRE_EQ(Award(kAdd4Actor), cv::GroundAward::kReplace);
  game->field = false;
  Tick();
  CHECK(game->ground_rules.empty());
}

std::ptrdiff_t OnlineNotices() {
  return std::ranges::count_if(test::Logged(), [](const std::string& line) {
    return line.starts_with("info: Archipelago: the game is in Online mode");
  });
}

TEST_CASE("an attempt that attached nothing refuses the ground placements") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.Stop();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  // Not Offline: the load is attempted but never reads the save, so nothing says it is vanilla.
  game->offline = false;
  test::Logged().clear();
  EnterBound(Carrier(kGeneratedSeed));
  for (int tick = 0; tick < 5; ++tick) Tick();
  CHECK_EQ(Award(kAdd4Actor), cv::GroundAward::kRefuse);
  CHECK_EQ(Award(kCoinActor), cv::GroundAward::kRefuse);
  // The player is told the cause and the way out, once a load, bosses included.
  CHECK_EQ(Reason(kAdd4Actor),
           u"Archipelago: no checks in Online mode, bosses included. Quit to the title and "
           u"choose Offline.");
  CHECK_EQ(OnlineNotices(), 1);

  // An unknown mode is refused too, but isn't called Online.
  game->offline_known = false;
  Reload(Carrier(kGeneratedSeed));
  for (int tick = 0; tick < 5; ++tick) Tick();
  CHECK_EQ(Award(kAdd4Actor), cv::GroundAward::kRefuse);
  CHECK_FALSE(Reason(kAdd4Actor).contains(u"Online"));
  CHECK_EQ(OnlineNotices(), 1);

  // Back in Offline the same character attaches, with no Online reason left over.
  game->offline_known = true;
  game->offline = true;
  Reload(Carrier(kGeneratedSeed));
  for (int tick = 0; tick < 5; ++tick) Tick();
  CHECK_EQ(Award(kAdd4Actor), cv::GroundAward::kReplace);
  CHECK_EQ(OnlineNotices(), 1);
}

TEST_CASE("a save played Online without a config is told nothing") {
  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  REQUIRE(ap::Start(saves));  // no archipelago.cfg
  game->offline = false;
  test::Logged().clear();
  EnterBound(Carrier(kGeneratedSeed));
  for (int tick = 0; tick < 5; ++tick) Tick();
  CHECK_EQ(Award(kAdd4Actor), cv::GroundAward::kVanilla);
  CHECK(Reason(kAdd4Actor).empty());
  CHECK_EQ(OnlineNotices(), 0);
}

TEST_CASE("a character bound to another kind of room is refused the ground placements") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.Stop();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  // The rig's character under a generated-room config can record nothing.
  EnterBound(BoundCarrier());
  for (int tick = 0; tick < 5; ++tick) Tick();
  CHECK_EQ(Award(kAdd4Actor), cv::GroundAward::kRefuse);
  CHECK_EQ(Award(kUc4Actor), cv::GroundAward::kRefuse);
  CHECK_FALSE(Reason(kAdd4Actor).empty());
}

// --- The first Heavy Axe chest (data/catalog.json, first_chest): one check from its opening.

constexpr int64_t kFirstChest = 611002;
constexpr std::string_view kChestActor = "BP_ItemBox2_1139";

void ChestRoom(fake::Room& room, int receiver) {
  GeneratedRoom(room);
  room.locations[kFirstChest] = {.item = kHeavyAxeItem, .receiver = receiver};
}

// The ChestOpened cv/ emits for a player's opening (research/chests.md, window 2).
void OpenChest(bool withheld = true, std::optional<bool> hold = true,
               std::string_view actor = kChestActor) {
  test::OnGameThread([&](ue::GameThread token) {
    cv::Emit(token, {.data = cv::ChestOpened{.actor = std::string(actor),
                                             .level = "St02_Underpass_GameBP",
                                             .package = "/Game/Maps/St02_Underpass_GameBP",
                                             .hold_name = "State",
                                             .hold_value = hold,
                                             .contents = {},
                                             .flags = {},
                                             .award_withheld = withheld}});
  });
}

// The chest's award the AP layer gave cv/ on the last tick; none without a rule.
std::optional<cv::GroundAward> ChestAward() {
  if (!game->chest_rule) return std::nullopt;
  CHECK_EQ(game->chest_rule->level, "St02_Underpass_GameBP");
  CHECK_EQ(game->chest_rule->actor, kChestActor);
  return game->chest_rule->award;
}

std::ptrdiff_t SentChecks(int64_t location) {
  const auto line = std::format("info: Archipelago: sending check {}", location);
  return std::ranges::count(test::Logged(), line);
}

TEST_CASE("an outbound chest already on the server stays silent after cold replay") {
  RuntimeFixture fixture;
  fake::Server server;
  const std::atomic<bool> hold = false;
  AnswerOutbound(server, hold);
  server.WithRoom([](fake::Room& room) {
    OutboundRoom(room);
    room.locations[kFirstChest] = {.item = kHeavyAxeItem, .receiver = 2};
  });
  bool lost_ack = false;
  bool restart = true;
  SUBCASE("a real opening after remote collection") {
    server.WithRoom([](fake::Room& room) { room.checked.insert(kFirstChest); });
  }
  SUBCASE("the server accepted the opening but its acknowledgment was lost") {
    lost_ack = true;
    SUBCASE("only the files survive") {}
    SUBCASE("the same attachment can still identify its new check") { restart = false; }
  }

  test::Logged().clear();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server) &&
           CachedReward(saves, kGeneratedSeed, kFirstChest, "Hookshot", "Script");
  }));
  if (lost_ack) {
    server.SetHook([&server](fake::Conn&, const fake::json& command) {
      if (command.value("cmd", "") != "LocationChecks") return false;
      // Commit this outgoing check in the loopback room without replying.
      for (const auto id : command.value("locations", std::vector<int64_t>{})) {
        server.WithRoom([id](fake::Room& room) { room.checked.insert(id); });
      }
      return true;
    });
  }
  OpenChest();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("LocationChecks") > 0 && Checked(server).contains(kFirstChest);
  }));
  Settle();
  CHECK(game->notices.empty());

  server.Stop();
  if (restart) RestartOutbound(fixture, saves);
  AnswerOutbound(server, hold);
  server.Start();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return std::ranges::contains(test::Logged(),
                                 std::string("info: Archipelago: confirmed check 611002")) &&
           CachedReward(saves, kGeneratedSeed, kFirstChest, "Hookshot", "Script");
  }));
  Settle();
  if (restart) {
    CHECK(game->notices.empty());
  } else {
    CHECK_EQ(game->notices, std::vector<std::string>{"Hookshot · Sent to Script"});
  }
  CHECK_EQ(game->grants, 0);
}

TEST_CASE("the first chest is one check, only from its withheld award and persistent hold") {
  const RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, kGeneratedSlotData);
  server.WithRoom([](fake::Room& room) { ChestRoom(room, 2); });
  test::Logged().clear();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));
  Tick();
  CHECK_EQ(ChestAward(), cv::GroundAward::kReplace);
  // The ground input never applies the chest's rule.
  CHECK_FALSE(std::ranges::contains(game->ground_rules, kChestActor, &cv::GroundRule::actor));

  // A vanilla opening, a withheld award without its hold, another chest, and ground evidence
  // with the chest's key: none is the check.
  OpenChest(false, true);
  OpenChest(true, false);
  OpenChest(true, std::nullopt);
  OpenChest(true, true, "BP_ItemBox_638");
  Take("BP_ItemBox2_1139");
  for (int tick = 0; tick < 40; ++tick) Tick();
  CHECK_FALSE(LoggedCheck(kFirstChest));
  CHECK(Checked(server).empty());
  CHECK(std::ranges::contains(
      test::Logged(), std::string("error: recording Archipelago chest check: the withheld award "
                                  "of BP_ItemBox2_1139 left no persistent hold, so no check")));

  // The opening, then the same evidence again: one check, sent once, no grant for Script's item.
  OpenChest();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kFirstChest);
  }));
  OpenChest();
  for (int tick = 0; tick < 40; ++tick) Tick();
  CHECK_EQ(Checked(server), std::set<int64_t>{kFirstChest});
  CHECK_EQ(SentChecks(kFirstChest), 1);
  CHECK_EQ(game->grants, 0);
}

TEST_CASE("an own-world item in the first chest is given once, as the opening's") {
  const RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, kGeneratedSlotData);
  server.WithRoom([](fake::Room& room) { ChestRoom(room, 1); });
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  OpenChest();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Count(kHeavyAxe) == 1;
  }));
  // The server's receipt of the same item is absorbed, with no second grant.
  for (int tick = 0; tick < 60; ++tick) {
    Tick();
    (void)Save();
  }
  CHECK(Checked(server).contains(kFirstChest));
  CHECK_EQ(Count(kHeavyAxe), 1);
  CHECK_EQ(game->grants, 1);
}

TEST_CASE("a chest opened offline is logged, survives a reload and is sent on reconnect") {
  const RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, kGeneratedSlotData);
  server.WithRoom([](fake::Room& room) { ChestRoom(room, 2); });
  test::Logged().clear();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));
  server.Stop();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(test::Logged(), std::string("info: Archipelago: disconnected"));
  }));
  // A disconnect changes nothing the chest's rule depends on.
  Tick();
  CHECK_EQ(ChestAward(), cv::GroundAward::kReplace);
  OpenChest();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(
        test::Logged(), std::string("info: Archipelago: check 611002 queued for reconnect"));
  }));

  HotReload(saves);
  server.Start();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kFirstChest);
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  // The library replays its log; the mod reports nothing again.
  CHECK_EQ(Checked(server), std::set<int64_t>{kFirstChest});
  CHECK_EQ(SentChecks(kFirstChest), 0);
}

TEST_CASE("the rig's chest stays vanilla while the attachment is unknown and once bound") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.WithRoom(RigRoom);
  server.Stop();
  test::Logged().clear();
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  // Not Offline: the attempt attaches nothing, which refuses the rig's own check.
  game->offline = false;
  EnterBound(BoundCarrier());
  for (int tick = 0; tick < 5; ++tick) Tick();
  CHECK_EQ(Award(kAdd4Actor), cv::GroundAward::kRefuse);
  CHECK_EQ(ChestAward(), cv::GroundAward::kVanilla);

  game->offline = true;
  server.Start();
  Reload(BoundCarrier());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("LocationScouts") > 0;
  }));
  Tick();
  CHECK_EQ(Award(kAdd4Actor), cv::GroundAward::kReplace);
  CHECK_EQ(ChestAward(), cv::GroundAward::kVanilla);
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_FALSE(LoggedCheck(kFirstChest));
}

TEST_CASE(
    "the first chest is refused while its check can't be recorded, and left alone without "
    "a config") {
  {
    const RuntimeFixture fixture;
    fake::Server server;
    server.Stop();
    REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
    game->offline = false;
    EnterBound(Carrier(kGeneratedSeed));
    for (int tick = 0; tick < 5; ++tick) Tick();
    CHECK_EQ(ChestAward(), cv::GroundAward::kRefuse);
    CHECK_FALSE(game->chest_rule.value_or(cv::GroundRule{}).reason.empty());

    // The rig's character under a generated-room config.
    game->offline = true;
    Reload(BoundCarrier());
    for (int tick = 0; tick < 5; ++tick) Tick();
    CHECK_EQ(ChestAward(), cv::GroundAward::kRefuse);
    // An opening accepted before its character became unrecordable is told, not dropped.
    test::Logged().clear();
    OpenChest();
    Tick();
    CHECK(std::ranges::contains(
        test::Logged(), std::string("error: recording Archipelago chest check: the withheld award "
                                    "of BP_ItemBox2_1139 came while its check can't be recorded, "
                                    "so no check")));

    // Outside the field there is no rule.
    game->field = false;
    Tick();
    CHECK_FALSE(game->chest_rule);
  }

  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  REQUIRE(ap::Start(saves));  // no archipelago.cfg
  EnterBound(Carrier(kGeneratedSeed));
  for (int tick = 0; tick < 5; ++tick) Tick();
  CHECK_FALSE(game->chest_rule);
  // Without a config a withheld opening is no check and no error.
  test::Logged().clear();
  OpenChest();
  Tick();
  CHECK(test::Logged().empty());
}

// --- The partner option (ap/partner.h), against the decompiled Underground scenes
// (research/story-order.md, "Partner"): Oliver from e01300 to e01500, Louis from e01700 or e01806
// until e02100.

constexpr uint8_t kYakumo = 1;  // ECharacterActionNPCType's Yakumo (Dumper-7 SDK)
constexpr uint8_t kLouis = 0;
constexpr uint8_t kOliver = 6;
constexpr ue::Object kPartnerActor{0x7100};

fake::json PartnerSlotData(const fake::json& partner) {
  fake::json slot_data = kGeneratedSlotData;
  slot_data["partner"] = partner;
  return slot_data;
}

// Connects a generated room's character whose save carries `buddy` into the Underground's field.
void EnterWithPartner(const RuntimeFixture& fixture, fake::Server& server,
                      const fake::json& slot_data, uint8_t buddy) {
  AnswerWithSlotData(server, slot_data);
  server.WithRoom(GeneratedRoom);
  game->buddy = buddy;
  game->partner_instance = buddy == cv::kNoBuddy ? ue::Object() : kPartnerActor;
  test::Logged().clear();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));
}

// Enough ticks for a due check and the native delay before the actor's removal.
void SettlePartner() {
  for (int tick = 0; tick < 200; ++tick) Tick();
}

TEST_CASE(
    "partner none sets aside a chosen partner once, as the native choice does, with a notice") {
  const RuntimeFixture fixture;
  fake::Server server;
  EnterWithPartner(fixture, server, PartnerSlotData("none"), kYakumo);
  SettlePartner();
  CHECK_EQ(game->buddy, cv::kNoBuddy);
  CHECK_EQ(game->partner_resets, 1);
  CHECK_EQ(game->partner_destroys, 1);
  CHECK_FALSE(game->partner_instance);
  CHECK_EQ(game->partner_notices, 1);

  // A partner chosen later in the menu (a SetBuddy call) is set aside the same way.
  game->buddy = kYakumo;
  game->partner_instance = kPartnerActor;
  ++game->partner_changes;
  SettlePartner();
  CHECK_EQ(game->partner_resets, 2);
  CHECK_EQ(game->partner_destroys, 2);
  CHECK_EQ(game->partner_notices, 2);
}

TEST_CASE("vanilla, a legacy room, an unreadable option and the rig leave the partner alone") {
  for (const auto& [name, slot_data] : {
           std::pair{"vanilla", PartnerSlotData("vanilla")},
           std::pair{"legacy", kGeneratedSlotData},
           std::pair{"passive", PartnerSlotData("passive")},
           std::pair{"number", PartnerSlotData(0)},
       }) {
    CAPTURE(name);
    const RuntimeFixture fixture;
    fake::Server server;
    EnterWithPartner(fixture, server, slot_data, kYakumo);
    SettlePartner();
    CHECK_EQ(game->buddy, kYakumo);
    CHECK_EQ(game->partner_resets, 0);
    CHECK_EQ(game->partner_notices, 0);
    const bool unreadable =
        std::string_view(name) == "passive" || std::string_view(name) == "number";
    CHECK_EQ(std::ranges::contains(test::Logged(),
                                   std::string("error: Archipelago: could not read the room's "
                                               "partner setting; the partner is left as is")),
             unreadable);
  }
  SUBCASE("the rig") {
    const RuntimeFixture fixture;
    fake::Server server;
    server.WithRoom(RigRoom);
    game->buddy = kYakumo;
    REQUIRE(ap::Start(Install(fixture, server.Url())));
    EnterBound(BoundCarrier());
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      return server.Count("LocationScouts") > 0;
    }));
    SettlePartner();
    CHECK_EQ(game->buddy, kYakumo);
    CHECK_EQ(game->partner_resets, 0);
  }
}

TEST_CASE("the Underground's story partners stay and a later one is set aside") {
  struct Case {
    const char* name = "";
    uint8_t buddy = cv::kNoBuddy;
    bool lane_ended = false;  // e02100
    bool set_aside = false;
  };
  for (const Case& c : {
           Case{.name = "Oliver in the lane", .buddy = kOliver, .lane_ended = false},
           Case{.name = "Oliver after the lane", .buddy = kOliver, .lane_ended = true},
           Case{.name = "Louis before e02100", .buddy = kLouis, .lane_ended = false},
           Case{.name = "Louis after e02100",
                .buddy = kLouis,
                .lane_ended = true,
                .set_aside = true},
           Case{.name = "Yakumo before the lane ends",
                .buddy = kYakumo,
                .lane_ended = false,
                .set_aside = true},
       }) {
    CAPTURE(c.name);
    const RuntimeFixture fixture;
    fake::Server server;
    game->lane_ended = c.lane_ended;
    EnterWithPartner(fixture, server, PartnerSlotData("none"), c.buddy);
    SettlePartner();
    CHECK_EQ(game->partner_resets, c.set_aside ? 1 : 0);
    CHECK_EQ(game->buddy, c.set_aside ? cv::kNoBuddy : c.buddy);
  }
}

TEST_CASE("travel into the Underground checks the partner again, with no SetBuddy call") {
  const RuntimeFixture fixture;
  fake::Server server;
  game->underground = false;
  EnterWithPartner(fixture, server, PartnerSlotData("none"), kYakumo);
  SettlePartner();
  REQUIRE_EQ(game->partner_resets, 0);

  // The loading frames between two fields are neither the title nor a field (cv::InField).
  game->field = false;
  for (int tick = 0; tick < 10; ++tick) Tick();
  game->underground = true;
  game->field = true;
  SettlePartner();
  CHECK_EQ(game->partner_resets, 1);
  CHECK_EQ(game->partner_destroys, 1);
  CHECK_EQ(game->buddy, cv::kNoBuddy);
}

TEST_CASE("an unknown or other field and an unsafe moment change nothing") {
  SUBCASE("the field did not resolve, or isn't the Underground") {
    for (const std::optional<bool> underground : {std::optional<bool>(), std::optional(false)}) {
      const RuntimeFixture fixture;
      fake::Server server;
      game->underground = underground;
      EnterWithPartner(fixture, server, PartnerSlotData("none"), kYakumo);
      SettlePartner();
      CHECK_EQ(game->buddy, kYakumo);
      CHECK_EQ(game->partner_resets, 0);
    }
  }
  SUBCASE("a menu, fade or cutscene defers the check until the game is ready") {
    const RuntimeFixture fixture;
    fake::Server server;
    game->grant_ready = false;
    EnterWithPartner(fixture, server, PartnerSlotData("none"), kYakumo);
    SettlePartner();
    CHECK_EQ(game->partner_resets, 0);
    game->grant_ready = true;
    SettlePartner();
    CHECK_EQ(game->partner_resets, 1);
    CHECK_EQ(game->partner_destroys, 1);
  }
}

TEST_CASE("the delayed removal never takes out a partner set after the reset") {
  const RuntimeFixture fixture;
  fake::Server server;
  EnterWithPartner(fixture, server, PartnerSlotData("none"), kYakumo);
  // Run until the reset, then let a scene set Louis before the removal is due.
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return game->partner_resets == 1;
  }));
  CHECK_EQ(game->partner_destroys, 0);
  game->buddy = kLouis;
  game->partner_instance = ue::Object(0x7200);
  ++game->partner_changes;
  SettlePartner();
  CHECK_EQ(game->partner_destroys, 0);
  CHECK_EQ(game->partner_resets, 1);
  CHECK_EQ(game->buddy, kLouis);
  CHECK_EQ(game->partner_instance, ue::Object(0x7200));
}

TEST_CASE("a SetBuddy call between the reset and the removal cancels the removal") {
  const RuntimeFixture fixture;
  fake::Server server;
  EnterWithPartner(fixture, server, PartnerSlotData("none"), kYakumo);
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return game->partner_resets == 1;
  }));
  // A scene set and released a partner: no partner and the same actor, but not the mod's reset.
  ++game->partner_changes;
  SettlePartner();
  CHECK_EQ(game->partner_destroys, 0);
  CHECK_EQ(game->partner_resets, 1);
  CHECK_EQ(game->partner_instance, kPartnerActor);
}

// --- Oliver's reward (data/catalog.json, oliver): one check from his withheld award.

constexpr int64_t kOliverCheck = 611003;
constexpr int64_t kSledgehammerItem = 610002;
constexpr std::string_view kSledgehammer =
    "CodeVein/Content/Characters/Blueprints/Player/Weapons/Hammer/DA_WeaponArticle_Hammer_A_Col2";

void OliverRoom(fake::Room& room, int receiver) {
  GeneratedRoom(room);
  room.locations[kOliverCheck] = {.item = kHeavyAxeItem, .receiver = receiver};
}

// The BossRewards cv/ emits for Oliver's final-phase reward call (research/bosses.md, "Live
// battles"), with the host row's award withheld or the game's.
void WinOliver(bool withheld = true, std::string_view symbol = "Boss_St02") {
  test::OnGameThread([&](ue::GameThread token) {
    if (withheld && game->boss_rule && game->boss_rule->defeat_symbol == symbol) {
      REQUIRE(game->boss_rule->keep_check(token));
    }
    cv::Emit(token, {.data = cv::BossRewards{
                         .actor = "BP_BossArea_St02",
                         .level = "St02_Underpass_Enemy",
                         .package = "/Game/Environment/St02_Underpass/Maps/St02_Underpass_Enemy",
                         .area_id = "None",
                         .defeat_symbol = std::string(symbol),
                         .append_defeat_symbol = {},
                         .phase = 1,
                         .host = {{.article = "DA_WeaponArticle_Hammer_A_Col2",
                                   .count = 1,
                                   .gain_only_once = false,
                                   .once_symbol = {}}},
                         .guest = {},
                         .co_op_host = {},
                         .co_op_guest = {},
                         .award_withheld = withheld}});
  });
}

// Whether the AP layer gave cv/ Oliver's catalog row to replace on the last tick.
bool OliverReplaced() {
  if (!game->boss_rule) return false;
  CHECK_EQ(game->boss_rule->defeat_symbol, "Boss_St02");
  CHECK_EQ(game->boss_rule->article, "DA_WeaponArticle_Hammer_A_Col2");
  CHECK_EQ(game->boss_rule->count, 1);
  return true;
}

// Starts a connected generated room whose Oliver holds an item for `receiver`.
struct OliverStart {
  bool checked = false;
  // Script's UC4 sent Vein a Sledgehammer, Oliver's vanilla weapon.
  bool sledgehammer_received = false;
};
void ConnectOliver(const RuntimeFixture& fixture, fake::Server& server, int receiver,
                   OliverStart start = {}) {
  AnswerWithSlotData(server, kGeneratedSlotData);
  server.WithRoom([&](fake::Room& room) {
    OliverRoom(room, receiver);
    if (start.checked) room.checked.insert(kOliverCheck);
    if (start.sledgehammer_received) room.items = {Remote(0, 611001, kSledgehammerItem)};
  });
  test::Logged().clear();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));
  Tick();
}

constexpr std::string_view kOliverVanillaError =
    "error: recording Archipelago boss check: BP_BossArea_St02's reward call recorded no withheld "
    "award, so check 611003 is not recorded";

TEST_CASE("Oliver's reward is one check, only from his withheld award") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectOliver(fixture, server, 2, {.checked = false, .sledgehammer_received = true});
  CHECK(OliverReplaced());

  // A received Sledgehammer, a vanilla award and another arena's withheld one: none is the check.
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Count(kSledgehammer) == 1;
  }));
  WinOliver(false);
  WinOliver(true, "Boss_St02_Sub1");
  for (int tick = 0; tick < 40; ++tick) Tick();
  CHECK_EQ(SentChecks(kOliverCheck), 0);
  CHECK_FALSE(Checked(server).contains(kOliverCheck));
  CHECK(std::ranges::contains(test::Logged(), std::string(kOliverVanillaError)));

  // The withheld award, then the same evidence again: one check, sent once, no grant for Script's.
  const int grants = game->grants;
  CHECK_EQ(grants, 1);
  WinOliver();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kOliverCheck);
  }));
  WinOliver();
  for (int tick = 0; tick < 40; ++tick) Tick();
  CHECK_EQ(SentChecks(kOliverCheck), 1);
  CHECK_EQ(Reports(server, kOliverCheck), 1);
  CHECK_EQ(game->grants, grants);
}

TEST_CASE("an own-world item at Oliver is given once, as his reward's") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectOliver(fixture, server, 1);
  for (int tick = 0; tick < 20; ++tick) Tick();
  WinOliver();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Count(kHeavyAxe) == 1;
  }));
  for (int tick = 0; tick < 60; ++tick) {
    Tick();
    (void)Save();
  }
  CHECK(Checked(server).contains(kOliverCheck));
  CHECK_EQ(Count(kHeavyAxe), 1);
  CHECK_EQ(Count(kSledgehammer), 0);
}

TEST_CASE("an already checked Oliver is still replaced, and gives nothing more") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectOliver(fixture, server, 2, {.checked = true, .sledgehammer_received = false});
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK(OliverReplaced());
  WinOliver();
  for (int tick = 0; tick < 40; ++tick) Tick();
  // A repeated report is harmless (archipelago/SPEC.md, "Checks belong to the slot").
  CHECK_EQ(Checked(server), std::set<int64_t>{kOliverCheck});
  CHECK_EQ(game->grants, 0);
  CHECK_FALSE(std::ranges::contains(test::Logged(), std::string(kOliverVanillaError)));
}

TEST_CASE("Oliver won in a busy session stays replaced and is reported once it is quiet") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectOliver(fixture, server, 2);
  game->session_busy = true;
  Tick();
  CHECK(OliverReplaced());
  WinOliver();
  for (int tick = 0; tick < 40; ++tick) Tick();
  CHECK_FALSE(Sent(server, kOliverCheck));
  game->session_busy = false;
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kOliverCheck);
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(Reports(server, kOliverCheck), 1);
}

TEST_CASE("Oliver's evidence taken while a report blocks the snapshot waits and is sent once") {
  const RuntimeFixture fixture;
  fake::Server server;
  // A grant's report runs with the snapshot blocked (ApplyWithBinding), as a failed report leaves
  // it until its repeat: the win comes then.
  game->during_grant = [] { WinOliver(); };
  ConnectOliver(fixture, server, 2, {.checked = false, .sledgehammer_received = true});
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return game->grants == 1;
  }));
  game->during_grant = nullptr;
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kOliverCheck);
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(Reports(server, kOliverCheck), 1);
  CHECK_EQ(Count(kSledgehammer), 1);
}

TEST_CASE("a changed character slot leaves Oliver vanilla and reports the missed check once") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectOliver(fixture, server, 2);
  REQUIRE(OliverReplaced());
  const auto keep = game->boss_rule.value_or(cv::BossRule{}).keep_check;
  REQUIRE(keep != nullptr);
  test::Logged().clear();
  game->slot = kSlot + 1;
  test::OnGameThread([keep](ue::GameThread token) { CHECK_FALSE(keep(token)); });
  WinOliver(false);
  game->slot = kSlot;
  for (int tick = 0; tick < 40; ++tick) Tick();
  // One error for the check, one for the goal: neither is the other character's.
  const auto errors = std::ranges::count_if(
      test::Logged(), [](const std::string& line) { return line.starts_with("error:"); });
  CHECK_EQ(errors, 2);
  CHECK(std::ranges::contains(test::Logged(), std::string(kOliverVanillaError)));
  CHECK(std::ranges::contains(
      test::Logged(), std::string("error: recording the Archipelago goal: BP_BossArea_St02 was "
                                  "defeated, but the goal is not recorded: the active character "
                                  "slot changed")));
  CHECK_EQ(SentChecks(kOliverCheck), 0);
  CHECK_FALSE(Sent(server, kOliverCheck));
  CHECK_EQ(server.Count("StatusUpdate"), 0U);
}

TEST_CASE("Oliver's check survives a reload before the arena event runs") {
  const RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, kGeneratedSlotData);
  server.WithRoom([](fake::Room& room) { OliverRoom(room, 2); });
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server) && OliverReplaced();
  }));
  const auto keep = game->boss_rule.value_or(cv::BossRule{}).keep_check;
  REQUIRE(keep != nullptr);
  test::OnGameThread([keep](ue::GameThread token) { REQUIRE(keep(token)); });
  HotReload(saves);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kOliverCheck);
  }));
  CHECK_EQ(Reports(server, kOliverCheck), 1);
}

TEST_CASE("Oliver won offline is logged, survives a reload and is sent once on reconnect") {
  const RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, kGeneratedSlotData);
  server.WithRoom([](fake::Room& room) { OliverRoom(room, 2); });
  test::Logged().clear();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));
  server.Stop();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(test::Logged(), std::string("info: Archipelago: disconnected"));
  }));
  // A disconnect doesn't give the Sledgehammer back.
  Tick();
  CHECK(OliverReplaced());
  WinOliver();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(
        test::Logged(), std::string("info: Archipelago: check 611003 queued for reconnect"));
  }));

  HotReload(saves);
  server.Start();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kOliverCheck);
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  // The library replays its log; the mod reports nothing again.
  CHECK_EQ(SentChecks(kOliverCheck), 0);
}

TEST_CASE("Oliver won offline reaches the server from the check log after the game exits") {
  RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, kGeneratedSlotData);
  server.WithRoom([](fake::Room& room) { OliverRoom(room, 2); });
  test::Logged().clear();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  const auto carrier = Carrier(kGeneratedSeed);
  EnterBound(carrier);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));
  server.Stop();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(test::Logged(), std::string("info: Archipelago: disconnected"));
  }));
  WinOliver();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(
        test::Logged(), std::string("info: Archipelago: check 611003 queued for reconnect"));
  }));

  // The game exits: the host's state goes with it, and only the check log on disk is left.
  test::Jobs().clear();
  ap::Stop();
  fixture.saved_state.clear();
  test::Logged().clear();
  server.Start();
  REQUIRE(ap::Start(saves));
  EnterBound(carrier);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kOliverCheck);
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(SentChecks(kOliverCheck), 0);
}

// --- The goal (data/catalog.json, goal_location): Oliver's final-phase reward call, and only it.

constexpr int kGoalStatus = 30;  // ClientStatus.CLIENT_GOAL
constexpr std::string_view kGoalReported =
    "info: Archipelago: goal reached; reported to the client library";

int GoalStatus(fake::Server& server) {
  return server.WithRoom([](const fake::Room& room) { return room.goal_status; });
}

TEST_CASE("only Oliver's victory reports the goal, whether or not his award was withheld") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectOliver(fixture, server, 2, {.checked = true, .sledgehammer_received = true});

  // His check already on the server (a release or !collect), his weapon received, another arena
  // won and no win at all, as in a lost fight: none is the goal.
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Count(kSledgehammer) == 1;
  }));
  WinOliver(true, "Boss_St02_Sub1");
  for (int tick = 0; tick < 40; ++tick) Tick();
  CHECK_EQ(GoalStatus(server), 0);
  CHECK_EQ(server.Count("StatusUpdate"), 0U);

  // The game's own award, as when the check couldn't be kept: still his victory.
  WinOliver(false);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return GoalStatus(server) == kGoalStatus;
  }));
  CHECK_EQ(std::ranges::count(test::Logged(), std::string(kGoalReported)), 1);
}

TEST_CASE("Oliver won in a busy session or before the outro ends reports the goal once quiet") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectOliver(fixture, server, 2);
  game->session_busy = true;
  WinOliver();
  game->field = false;  // the outro
  for (int tick = 0; tick < 40; ++tick) Tick();
  game->session_busy = false;
  for (int tick = 0; tick < 40; ++tick) Tick();
  CHECK_EQ(server.Count("StatusUpdate"), 0U);
  CHECK_FALSE(std::ranges::contains(test::Logged(), std::string(kGoalReported)));

  game->field = true;
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return GoalStatus(server) == kGoalStatus;
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(std::ranges::count(test::Logged(), std::string(kGoalReported)), 1);
}

TEST_CASE("Oliver won in a busy session keeps the goal across a reload and reports it quiet") {
  const RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, kGeneratedSlotData);
  server.WithRoom([](fake::Room& room) { OliverRoom(room, 2); });
  test::Logged().clear();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server) && OliverReplaced();
  }));
  game->session_busy = true;
  WinOliver();
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(server.Count("StatusUpdate"), 0U);

  HotReload(saves);
  game->session_busy = false;
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return GoalStatus(server) == kGoalStatus;
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(std::ranges::count(test::Logged(), std::string(kGoalReported)), 1);
}

TEST_CASE("Oliver won before a busy departure reports the goal only when that save returns") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectOliver(fixture, server, 2);
  const auto carrier = game->table;
  game->session_busy = true;
  WinOliver();
  for (int tick = 0; tick < 20; ++tick) Tick();
  ToTitle();
  game->session_busy = false;
  CHECK_EQ(server.Count("StatusUpdate"), 0U);

  // Another character of the same room, quiet: the victory isn't its own.
  EnterBound(Carrier(kGeneratedSeed));
  for (int tick = 0; tick < 50; ++tick) Tick();
  CHECK_EQ(server.Count("StatusUpdate"), 0U);
  ToTitle();

  EnterBound(carrier);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return GoalStatus(server) == kGoalStatus;
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(std::ranges::count(test::Logged(), std::string(kGoalReported)), 1);
}

TEST_CASE("Oliver won while the snapshot is blocked reports the goal when that save returns") {
  const RuntimeFixture fixture;
  fake::Server server;
  // The grant's binding write fails, so the snapshot stays blocked (ApplyWithBinding) until the
  // character's save is loaded again.
  game->during_grant = [] { game->fail_write = true; };
  AnswerWithSlotData(server, kGeneratedSlotData);
  server.WithRoom([&](fake::Room& room) {
    OliverRoom(room, 2);
    room.items = {Remote(0, 611001, kSledgehammerItem)};
  });
  test::Logged().clear();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  const auto carrier = Carrier(kGeneratedSeed);
  EnterBound(carrier);
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return game->grants == 1;
  }));
  game->during_grant = nullptr;
  WinOliver();
  for (int tick = 0; tick < 40; ++tick) Tick();
  CHECK_EQ(server.Count("StatusUpdate"), 0U);
  CHECK_FALSE(std::ranges::contains(test::Logged(), std::string(kGoalReported)));

  // The title, then the same character's last native save.
  game->fail_write = false;
  ToTitle();
  CHECK_EQ(server.Count("StatusUpdate"), 0U);
  EnterBound(carrier);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return GoalStatus(server) == kGoalStatus;
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(std::ranges::count(test::Logged(), std::string(kGoalReported)), 1);
}

TEST_CASE("Oliver won offline reaches the server as the goal after the game exits") {
  RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, kGeneratedSlotData);
  server.WithRoom([](fake::Room& room) { OliverRoom(room, 2); });
  test::Logged().clear();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  const auto carrier = Carrier(kGeneratedSeed);
  EnterBound(carrier);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));
  server.Stop();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(test::Logged(), std::string("info: Archipelago: disconnected"));
  }));
  WinOliver();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(test::Logged(), std::string(kGoalReported));
  }));

  // The game exits: only the check log on disk is left, and the library replays its goal.
  test::Jobs().clear();
  ap::Stop();
  fixture.saved_state.clear();
  test::Logged().clear();
  server.Start();
  REQUIRE(ap::Start(saves));
  EnterBound(carrier);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return GoalStatus(server) == kGoalStatus;
  }));

  // A later, replayed win only repeats the idempotent report.
  WinOliver();
  for (int tick = 0; tick < 40; ++tick) Tick();
  CHECK_EQ(GoalStatus(server), kGoalStatus);
  CHECK_EQ(std::ranges::count(test::Logged(), std::string(kGoalReported)), 1);
}

TEST_CASE("Oliver stays vanilla without a config, in the rig and for another kind of room") {
  SUBCASE("no config") {
    const RuntimeFixture fixture;
    REQUIRE(ap::Start(fixture.root / "SaveGames"));
    EnterBound(Carrier(kGeneratedSeed));
    for (int tick = 0; tick < 5; ++tick) Tick();
    CHECK_FALSE(OliverReplaced());
  }
  SUBCASE("the rig, where he is no check") {
    const RuntimeFixture fixture;
    fake::Server server;
    server.WithRoom(RigRoom);
    test::Logged().clear();
    REQUIRE(ap::Start(Install(fixture, server.Url())));
    EnterBound(BoundCarrier());
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      return server.Count("LocationScouts") > 0;
    }));
    Tick();
    CHECK_FALSE(OliverReplaced());
    WinOliver(false);
    for (int tick = 0; tick < 5; ++tick) Tick();
    CHECK_FALSE(std::ranges::contains(test::Logged(), std::string(kOliverVanillaError)));
  }
  SUBCASE("the rig's character under a generated-room config") {
    const RuntimeFixture fixture;
    fake::Server server;
    server.Stop();
    test::Logged().clear();
    REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
    EnterBound(BoundCarrier());
    for (int tick = 0; tick < 5; ++tick) Tick();
    CHECK_FALSE(OliverReplaced());
    WinOliver(false);
    for (int tick = 0; tick < 5; ++tick) Tick();
    CHECK_FALSE(LoggedCheck(kOliverCheck));
    CHECK_FALSE(std::ranges::contains(test::Logged(), std::string(kOliverVanillaError)));
  }
}

// --- Oliver's entry (#121): the room's `oliver_seal` setting and the save's Seal receipt.

constexpr int64_t kSealItem = 610004;  // data/catalog.json: Seal: Oliver Collins
// The apworld's slot data with `oliver_seal: true` (apworld/codevein/__init__.py).
const fake::json kSealSlotData = {{"slot_data_version", 1},
                                  {"data_version", 2},
                                  {"goal", "oliver"},
                                  {"features", {{"extra_pickups", false}, {"oliver_seal", true}}}};

std::optional<ap::OliverEntry> Entry() {
  std::optional<ap::OliverEntry> entry;
  test::OnGameThread([&](ue::GameThread token) { entry = ap::OliverEntryFor(token); });
  return entry;
}

// Starts a generated room answering with `slot_data`, whose server sent Vein `items`, and enters
// a new bound character of it once connected and its items are delivered.
fs::path ConnectSeal(const RuntimeFixture& fixture, fake::Server& server,
                     const fake::json& slot_data, const std::vector<archipelago::Item>& items,
                     bool oliver_checked = false) {
  AnswerWithSlotData(server, slot_data);
  server.WithRoom([&](fake::Room& room) {
    OliverRoom(room, 2);
    room.items = items;
    if (oliver_checked) room.checked.insert(kOliverCheck);
  });
  test::Logged().clear();
  const auto saves = InstallGenerated(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server) && Applied(static_cast<int64_t>(items.size()));
  }));
  Tick();
  return saves;
}

TEST_CASE("Oliver's entry is open without a config, in the rig and in a room without the gate") {
  SUBCASE("no config") {
    const RuntimeFixture fixture;
    REQUIRE(ap::Start(fixture.root / "SaveGames"));
    EnterBound(Carrier(kGeneratedSeed));
    for (int tick = 0; tick < 5; ++tick) Tick();
    CHECK_EQ(Entry(), ap::OliverEntry::kOpen);
    CHECK_FALSE(game->arena_closed);
  }
  SUBCASE("the rig, which has no Seal") {
    const RuntimeFixture fixture;
    fake::Server server;
    server.WithRoom(RigRoom);
    test::Logged().clear();
    REQUIRE(ap::Start(Install(fixture, server.Url())));
    EnterBound(BoundCarrier());
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      // Scouting can reach the server before the game thread processes Connected.
      return Connected(server);
    }));
    Tick();
    CHECK_EQ(Entry(), ap::OliverEntry::kOpen);
    CHECK_FALSE(game->arena_closed);
  }
  SUBCASE("a generated room with oliver_seal off") {
    const RuntimeFixture fixture;
    fake::Server server;
    ConnectSeal(fixture, server, kGeneratedSlotData, {});
    CHECK_EQ(Entry(), ap::OliverEntry::kOpen);
    CHECK_FALSE(game->arena_closed);
  }
  SUBCASE("the rig's character under a generated-room config is not known to be ungated") {
    const RuntimeFixture fixture;
    fake::Server server;
    server.Stop();
    REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
    EnterBound(BoundCarrier());
    for (int tick = 0; tick < 5; ++tick) Tick();
    CHECK_EQ(Entry(), ap::OliverEntry::kUnknown);
    CHECK(game->arena_closed);
  }
}

TEST_CASE("an enabled gate stays shut without the Seal, whatever else, and opens when it arrives") {
  const RuntimeFixture fixture;
  fake::Server server;
  // Oliver's reward already checked on the server (a release or !collect) and his weapon
  // received: neither is the Seal.
  ConnectSeal(fixture, server, kSealSlotData, {Remote(0, 611001, kSledgehammerItem)}, true);
  CHECK_EQ(Count(kSledgehammer), 1);
  CHECK_EQ(Entry(), ap::OliverEntry::kSealMissing);
  for (int tick = 0; tick < 40; ++tick) Tick();
  CHECK_EQ(Entry(), ap::OliverEntry::kSealMissing);
  CHECK_EQ(server.Count("StatusUpdate"), 0U);
  // A missing Seal enforces the block continuously. No entry has been attempted.
  CHECK(game->arena_closed);
  CHECK_EQ(game->arena_closes, 1);
  CHECK(game->notices.empty());
  // A reconnect in the same field asks again without an attempt.
  const auto connects = server.Count("Connect");
  const int attempts = game->arena_attempts;
  server.Stop();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(test::Logged(), std::string("info: Archipelago: disconnected"));
  }));
  server.Start();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server) && server.Count("Connect") > connects;
  }));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return game->arena_attempts > attempts;
  }));
  CHECK(game->arena_closed);
  CHECK(game->notices.empty());

  // The Seal arrives while the player waits: open at the next tick once delivered, no reload.
  server.Give({Remote(1, 611002, kSealItem)});
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(2);
  }));
  Tick();
  CHECK_EQ(Entry(), ap::OliverEntry::kOpen);
  CHECK_FALSE(game->arena_closed);
  CHECK_EQ(game->arena_opens, 1);
  CHECK_EQ(server.Count("StatusUpdate"), 0U);
}

TEST_CASE("only a fresh Oliver denial shows the centered warning") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectSeal(fixture, server, kSealSlotData, {});
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Entry() == ap::OliverEntry::kSealMissing;
  }));
  Tick();
  REQUIRE(game->arena_closed);
  REQUIRE(game->notices.empty());
  game->arena_denied = true;
  Tick();
  CHECK_EQ(game->notices, std::vector<std::string>{
                              "Oliver's arena is closed until you receive Seal: Oliver Collins."});
  for (int i = 0; i < 40; ++i) Tick();
  CHECK_EQ(game->notices.size(), 1U);
  game->arena_denied = true;  // A second denial after the game layer saw separation.
  Tick();
  CHECK_EQ(game->notices.size(), 2U);
  CHECK_EQ(game->arena_closes, 1);
  CHECK(game->arena_closed);
}

TEST_CASE("Oliver drops a queued warning when its context changes") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectSeal(fixture, server, kSealSlotData, {});
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Entry() == ap::OliverEntry::kSealMissing;
  }));
  Tick();
  REQUIRE(game->arena_closed);
  game->arena_denied = true;
  test::OnGameThread(&ap::OnTick);
  SUBCASE("session") { game->session_busy = true; }
  SUBCASE("grant not ready") { game->grant_ready = false; }
  SUBCASE("another slot") { game->slot = kSlot + 1; }
  SUBCASE("field left") {
    game->field = false;
    test::OnGameThread(&ap::OnTick);
  }
  SUBCASE("the Seal is delivered before the warning runs") {
    auto& jobs = test::Jobs();
    const auto queued = std::ranges::find(jobs, "Archipelago Oliver gate", &test::QueuedJob::name);
    REQUIRE(queued != jobs.end());
    auto waiting = std::move(*queued);
    jobs.erase(queued);
    server.Give({Remote(0, 611002, kSealItem)});
    REQUIRE(fake::WaitUntil([] {
      Tick();
      return Applied(1);
    }));
    REQUIRE(Entry() == ap::OliverEntry::kOpen);
    jobs.push_back(std::move(waiting));
    test::RunJobs();
    CHECK_FALSE(game->arena_closed);
    CHECK_EQ(game->arena_opens, 1);
  }
  SUBCASE("stale brush") { game->arena_closed = false; }
  SUBCASE("brush lookup failed") {
    game->arena_lookup_failed = true;
    test::RunJobs();
    Tick();
    CHECK(game->arena_closed);
    CHECK_EQ(std::ranges::count(test::Logged(),
                                std::string("error: gating Oliver's arena: brush lookup failed")),
             1);
    server.Give({Remote(0, 611002, kSealItem)});
    REQUIRE(fake::WaitUntil([] {
      Tick();
      return Applied(1) && !game->arena_closed;
    }));
  }
  test::RunJobs();
  game->session_busy = false;
  game->grant_ready = true;
  game->slot = kSlot;
  game->field = true;
  Tick();
  CHECK(game->notices.empty());
  CHECK_FALSE(game->arena_denied);
}

TEST_CASE("an enabled gate's Seal opens it across a disconnect and offline after a cold start") {
  RuntimeFixture fixture;
  fake::Server server;
  const auto saves = ConnectSeal(fixture, server, kSealSlotData, {Remote(0, 611001, kSealItem)});
  CHECK_EQ(Entry(), ap::OliverEntry::kOpen);
  const auto saved = Save();

  server.Stop();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(test::Logged(), std::string("info: Archipelago: disconnected"));
  }));
  CHECK_EQ(Entry(), ap::OliverEntry::kOpen);

  // A cold Continue offline: the room's setting isn't known yet, but the save's own Seal, in its
  // receipts as the item list cache verifies them, opens the gate whatever the setting is.
  test::Jobs().clear();
  ap::Stop();
  fixture.saved_state.clear();
  test::Logged().clear();
  REQUIRE(ap::Start(saves));
  EnterBound(saved);
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(Entry(), ap::OliverEntry::kOpen);
  server.Start();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));
  Tick();
  CHECK_EQ(Entry(), ap::OliverEntry::kOpen);
}

TEST_CASE("an enabled gate stays unknown before the room says and with slot data it can't read") {
  SUBCASE("no connection this session") {
    const RuntimeFixture fixture;
    fake::Server server;
    AnswerWithSlotData(server, kSealSlotData);
    server.WithRoom([](fake::Room& room) { OliverRoom(room, 2); });
    server.Stop();
    REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
    EnterBound(Carrier(kGeneratedSeed));
    for (int tick = 0; tick < 20; ++tick) Tick();
    CHECK_EQ(Entry(), ap::OliverEntry::kUnknown);
    CHECK(game->arena_closed);
    game->arena_denied = true;
    Tick();
    CHECK(game->notices.empty());
    CHECK_FALSE(game->arena_denied);
  }
  SUBCASE("an incompatible room after an open one keeps neither its setting nor the receipt") {
    const RuntimeFixture fixture;
    fake::Server server;
    ConnectSeal(fixture, server, kSealSlotData, {Remote(0, 611001, kSealItem)});
    CHECK_EQ(Entry(), ap::OliverEntry::kOpen);
    const auto saved = Save();
    auto incompatible = kSealSlotData;
    incompatible["data_version"] = 1;
    AnswerWithSlotData(server, incompatible);
    const auto connects = server.Count("Connect");
    Reload(saved);
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      return server.Count("Connect") > connects && server.OpenConnections() == 0;
    }));
    for (int tick = 0; tick < 20; ++tick) Tick();
    CHECK_EQ(Entry(), ap::OliverEntry::kUnknown);
    CHECK(game->arena_closed);
    game->arena_denied = true;
    Tick();
    CHECK(game->notices.empty());
    CHECK_FALSE(game->arena_denied);
  }
}

TEST_CASE("a new character's first bind to a gated room is missing its Seal, whoever had one") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectSeal(fixture, server, kSealSlotData, {Remote(0, 611001, kSealItem)});
  REQUIRE_EQ(Entry(), ap::OliverEntry::kOpen);

  // A new room with the same seed and slot and no receipts yet, so the new character gets no Seal.
  server.WithRoom([](fake::Room& room) { room.items.clear(); });
  auto record = cv::EncodeSaveRecord(kSlot, archipelago::SaveBinding::Create().Encode());
  REQUIRE(record);
  Reload(*record);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    (void)Save();
    return Live().Bound();
  }));
  Tick();
  CHECK_EQ(Entry(), ap::OliverEntry::kSealMissing);
  CHECK(game->arena_closed);
}

TEST_CASE("a gate that can't close yet waits a retry, then closes, and opens before unload") {
  const RuntimeFixture fixture;
  fake::Server server;
  game->session_busy = true;
  ConnectSeal(fixture, server, kSealSlotData, {});
  CHECK_FALSE(game->arena_closed);  // no effect in a busy session

  game->session_busy = false;
  game->arena = cv::ArenaGate::kOccupied;  // the player stands in the trigger
  for (int tick = 0; tick < 40; ++tick) Tick();
  CHECK_FALSE(game->arena_closed);

  game->arena = cv::ArenaGate::kClosed;
  for (int tick = 0; tick < 40; ++tick) Tick();
  CHECK(game->arena_closed);

  CHECK(game->notices.empty());  // Deferred close without player contact.
  StopMod();
  CHECK_FALSE(game->arena_closed);
  CHECK_EQ(game->arena_opens, 1);
}

TEST_CASE("a field whose loaded level has no arena is tried once, not retried") {
  const RuntimeFixture fixture;
  fake::Server server;
  game->arena = cv::ArenaGate::kAbsent;
  ConnectSeal(fixture, server, kSealSlotData, {});
  const int attempts = game->arena_attempts;
  CHECK_GE(attempts, 1);
  for (int tick = 0; tick < 100; ++tick) Tick();
  CHECK_EQ(game->arena_attempts, attempts);
  CHECK_FALSE(game->arena_closed);
}

// --- Remote checks (#95): `!collect`, `!release` and admin checks of Vein's locations.

// Room d's shape (research/ap-test-rig.md, "Remote checks"): Add4, the first chest and Oliver hold
// Script's items, UC4 Vein's own Heavy Axe. Script plays another game, so an outbound notice has
// names.
void RemoteRoom(fake::Room& room) {
  OutboundRoom(room);
  room.locations[kUc4] = {.item = kHeavyAxeItem, .receiver = 1};
  room.locations[kFirstChest] = {.item = kBowItem, .receiver = 2};
  room.locations[kOliverCheck] = {.item = kBowItem, .receiver = 2};
}

// The server checks `locations` in Vein's world, as `!collect`, `!release` or an admin does, and
// tells open connections with a RoomUpdate (MultiServer.py's checked_locations update).
void CheckRemotely(fake::Server& server, const std::set<int64_t>& locations) {
  server.WithRoom(
      [&](fake::Room& room) { room.checked.insert(locations.begin(), locations.end()); });
  server.Send(
      fake::json::array({{{"cmd", "RoomUpdate"}, {"checked_locations", fake::json(locations)}}}));
}

// Vein's own find, as the server sends it after a release: found by slot 1 at `location`.
archipelago::Item Released(int64_t location, int64_t item) {
  return {.index = 0, .item = item, .location = location, .player = 1, .flags = 0};
}

// Whether the mod handed `location` to the library (ap/check_recovery.cc's LogCheck lines).
bool Reported(int64_t location) {
  return std::ranges::any_of(test::Logged(), [&](const std::string& line) {
    return line == std::format("info: Archipelago: sending check {}", location) ||
           line == std::format("info: Archipelago: check {} queued for reconnect", location);
  });
}

// Connects Vein to RemoteRoom, whose server has already checked `checked`.
void ConnectRemote(const RuntimeFixture& fixture, fake::Server& server,
                   const std::atomic<bool>& hold, const std::set<int64_t>& checked = {}) {
  AnswerOutbound(server, hold);
  server.WithRoom([&](fake::Room& room) {
    RemoteRoom(room);
    room.checked = checked;
  });
  test::Logged().clear();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  // Start outside the field so the first field tick reconciles even if a previous fixture
  // ended with the same collected ground items.
  Tick();
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server) && server.Count("GetDataPackage") > 0;
  }));
  Settle();
}

// The triggers the AP layer has hidden (cv/collected_triggers.h), by actor.
std::set<std::string> Hidden() {
  return {game->hidden_triggers.begin(), game->hidden_triggers.end()};
}

// Ticks until `hidden` is what the AP layer has hidden, or fails.
void SettleHidden(const std::set<std::string>& hidden) {
  CHECK(fake::WaitUntil([&] {
    Tick();
    return Hidden() == hidden;
  }));
  Settle();
}

TEST_CASE("a remote collect reports, grants and shows nothing, live, offline and on reconnect") {
  const RuntimeFixture fixture;
  fake::Server server;
  const std::atomic<bool> hold = false;
  ConnectRemote(fixture, server, hold);
  const std::set<int64_t> collected = {kAdd4, kFirstChest, kOliverCheck};

  // Script's `!collect` while Vein plays, then a repeated update.
  CheckRemotely(server, {kAdd4, kFirstChest});
  CheckRemotely(server, {kAdd4, kFirstChest});
  Settle();

  // Oliver checked while Vein is dropped, on the server only; the reconnect's Connected lists all
  // three checked.
  server.Drop();
  server.WithRoom([](fake::Room& room) { room.checked.insert(kOliverCheck); });
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(test::Logged(), std::string("info: Archipelago: disconnected"));
  }));
  Settle();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") >= 2 &&
           std::ranges::count(test::Logged(), std::string("info: Archipelago: "
                                                          "connected as slot 1")) >= 2;
  }));
  Settle();

  for (const auto location : collected) {
    CHECK_FALSE(Reported(location));
    CHECK_EQ(Reports(server, location), 0);
  }
  CHECK_EQ(server.Count("StatusUpdate"), 0U);
  CHECK(game->notices.empty());
  CHECK_EQ(game->grants, 0);
  CHECK_EQ(Checked(server), collected);
  // Only Add4 loses its prompt. The chest keeps Open and its replacement rule.
  SettleHidden({std::string(kAdd4Actor)});
  CHECK_EQ(game->triggers_shown, 0);
  CHECK_EQ(Award(kAdd4Actor), cv::GroundAward::kReplace);
  CHECK_EQ(Award(kUc4Actor), cv::GroundAward::kReplace);
  CHECK_EQ(ChestAward(), cv::GroundAward::kReplace);
  CHECK(OliverReplaced());

  // The other Awake placement stays Vein's own check, with its own item once.
  Take("FieldTrigger_Item_UC4");
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kUc4) && Count(kHeavyAxe) == 1;
  }));
  Settle();
  CHECK_EQ(game->grants, 1);
  CHECK(game->notices.empty());
}

TEST_CASE("a live collect leaves the chest openable and its real opening reports once") {
  const RuntimeFixture fixture;
  fake::Server server;
  const std::atomic<bool> hold = false;
  ConnectRemote(fixture, server, hold);
  CHECK_EQ(ChestAward(), cv::GroundAward::kReplace);

  // Add4 in the same update lets us wait until the client has reconciled both placements.
  CheckRemotely(server, {kAdd4, kFirstChest});
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Hidden().contains(std::string(kAdd4Actor));
  }));
  CHECK_EQ(Hidden(), std::set<std::string>{std::string(kAdd4Actor)});
  CHECK_FALSE(Reported(kFirstChest));
  CHECK_EQ(ChestAward(), cv::GroundAward::kReplace);
  OpenChest();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Reported(kFirstChest);
  }));

  // Repeated evidence and a return to the field must not pay or announce the check again.
  OpenChest();
  CheckRemotely(server, {kAdd4, kFirstChest});
  game->field = false;
  Tick();
  game->field = true;
  const int attempts = game->trigger_attempts;
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return game->trigger_attempts > attempts;
  }));
  Settle();
  CHECK_EQ(Hidden(), std::set<std::string>{std::string(kAdd4Actor)});
  CHECK_EQ(game->triggers_shown, 0);
  CHECK_EQ(SentChecks(kFirstChest), 1);
  CHECK_EQ(game->grants, 0);
  CHECK(game->notices.empty());
}

TEST_CASE("a released chest stays openable after its own indexed item arrives") {
  const RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, kGeneratedSlotData);
  server.WithRoom([](fake::Room& room) {
    ChestRoom(room, 1);
    room.checked.insert(kFirstChest);
  });
  server.Give({Released(kFirstChest, kHeavyAxeItem)});
  test::Logged().clear();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([] {
    Tick();
    (void)Save();
    return Applied(1);
  }));
  for (int tick = 0; tick < 60; ++tick) Tick();
  CHECK(Hidden().empty());
  CHECK_EQ(Count(kHeavyAxe), 1);
  CHECK_EQ(ChestAward(), cv::GroundAward::kReplace);
  OpenChest();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Reported(kFirstChest);
  }));
  Settle();
  CHECK_EQ(Count(kHeavyAxe), 1);
  CHECK_EQ(game->grants, 1);
  CHECK(game->notices.empty());
}

TEST_CASE("a collected trigger is hidden only for the attached character's slot") {
  const RuntimeFixture fixture;
  fake::Server server;
  const std::atomic<bool> hold = false;
  ConnectRemote(fixture, server, hold);
  CheckRemotely(server, {kAdd4});
  SettleHidden({std::string(kAdd4Actor)});

  // Another slot active in place: nothing more is hidden for it, and what was is shown.
  game->slot = kSlot + 1;
  CheckRemotely(server, {kUc4});
  SettleHidden({});
  CHECK_EQ(game->triggers_shown, 1);

  // The attached slot again: its collected triggers are hidden after all.
  game->slot = kSlot;
  SettleHidden({std::string(kAdd4Actor), std::string(kUc4Actor)});
}

TEST_CASE("an unreadable character slot hides nothing and is logged once") {
  const RuntimeFixture fixture;
  fake::Server server;
  const std::atomic<bool> hold = false;
  ConnectRemote(fixture, server, hold);
  game->slot_known = false;
  test::Logged().clear();
  CheckRemotely(server, {kAdd4});

  // The update arrives on the client's thread: wait for the failure it leads to, then tick through
  // several of the job's 30-tick polls, which must neither log it again nor hide anything.
  const auto failures = [] {
    return std::ranges::count(
        test::Logged(),
        std::string("error: hiding collected triggers: injected slot lookup failure"));
  };
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return failures() > 0;
  }));
  for (int tick = 0; tick < 150; ++tick) Tick();
  Settle();
  CHECK(Hidden().empty());
  CHECK_EQ(failures(), 1);
  game->slot_known = true;
}

TEST_CASE("a disabled Coin and a placement taken here are never hidden") {
  const RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, kGeneratedSlotData);  // extra_pickups off
  server.WithRoom([](fake::Room& room) { GroundRoom(room, true); });
  test::Logged().clear();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  EnterBound(Carrier(kGeneratedSeed));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));

  Take("BP_FieldTriggerItem_Add4");
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kAdd4);
  }));
  CheckRemotely(server, {kAdd4, kUc4, kCoin});
  SettleHidden({std::string(kUc4Actor)});
  for (int tick = 0; tick < 60; ++tick) Tick();
  CHECK_EQ(Hidden(), std::set<std::string>{std::string(kUc4Actor)});
}

TEST_CASE("without the config nothing is hidden, and a trigger an earlier load hid is shown") {
  const RuntimeFixture fixture;
  game->hidden_triggers = {std::string(kAdd4Actor)};
  REQUIRE(ap::Start(fixture.root / "SaveGames"));
  EnterBound(Carrier(kGeneratedSeed));
  SettleHidden({});
  CHECK_EQ(game->triggers_shown, 1);
  const int attempts = game->trigger_attempts;
  for (int tick = 0; tick < 60; ++tick) Tick();
  CHECK_EQ(game->trigger_attempts, attempts);
}

TEST_CASE("a remotely checked placement taken in the game reports the take and gives nothing") {
  const RuntimeFixture fixture;
  fake::Server server;
  const std::atomic<bool> hold = false;
  // Checked before the connection, so Connected lists them: a live update can arrive after a take,
  // and then the take was the first the client knew of.
  ConnectRemote(fixture, server, hold, {kAdd4, kFirstChest, kOliverCheck});

  // The player's real take, opening and win after the collect: each is a local check for the
  // library (archipelago/SPEC.md, "Checks"), a duplicate on the server, with no item and no
  // outbound notice, since the item already went to Script.
  Take("BP_FieldTriggerItem_Add4");
  OpenChest();
  WinOliver();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Reported(kAdd4) && Reported(kFirstChest) && Reported(kOliverCheck);
  }));
  Settle();
  CHECK(game->notices.empty());
  CHECK_EQ(game->grants, 0);
  // Only the real victory is the goal, once.
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return GoalStatus(server) == kGoalStatus;
  }));
  CHECK_EQ(std::ranges::count(test::Logged(), std::string(kGoalReported)), 1);
}

TEST_CASE("a released own item arrives once, from the receipt or the take, whichever comes first") {
  const RuntimeFixture fixture;
  fake::Server server;
  const std::atomic<bool> hold = false;
  ConnectRemote(fixture, server, hold);

  SUBCASE("the receipt, then the take") {
    CheckRemotely(server, {kUc4});
    server.Give({Released(kUc4, kHeavyAxeItem)});
    REQUIRE(fake::WaitUntil([] {
      Tick();
      (void)Save();
      return Applied(1);
    }));
    CHECK_EQ(Count(kHeavyAxe), 1);
    Take("FieldTrigger_Item_UC4");
    REQUIRE(fake::WaitUntil([] {
      Tick();
      return Reported(kUc4);
    }));
  }
  SUBCASE("checked with no receipt yet: nothing until the take or the receipt") {
    CheckRemotely(server, {kUc4});
    Settle();
    // A checked location is not a receipt the save already has.
    CHECK_EQ(Count(kHeavyAxe), 0);
    CHECK_EQ(game->grants, 0);
    Take("FieldTrigger_Item_UC4");
    REQUIRE(fake::WaitUntil([] {
      Tick();
      (void)Save();
      return Count(kHeavyAxe) == 1;
    }));
    server.Give({Released(kUc4, kHeavyAxeItem)});
    REQUIRE(fake::WaitUntil([] {
      Tick();
      (void)Save();
      return Applied(1);
    }));
  }
  for (int tick = 0; tick < 60; ++tick) {
    Tick();
    (void)Save();
  }
  CHECK_EQ(Count(kHeavyAxe), 1);
  CHECK_EQ(game->grants, 1);
  CHECK(game->notices.empty());
}

}  // namespace
}  // namespace cvap
