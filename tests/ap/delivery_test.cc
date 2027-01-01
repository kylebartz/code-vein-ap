// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/delivery.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "doctest/doctest.h"
#include "gml/archipelago/check_log.h"
#include "gml/archipelago/item_list_cache.h"
#include "gml/archipelago/items.h"
#include "gml/archipelago/location_cache.h"

#include "ap/connection_menu.h"
#include "ap/connection_panel.h"
#include "ap/fake_runtime.h"
#include "ap/generated.h"
#include "ap/inventory_menu.h"
#include "ap/menu_actions.h"
#include "ap/rig.h"
#include "ap/save_binding.h"
#include "archipelago/tests/fake_server.h"
#include "base/error.h"
#include "cv/arena_gate.h"
#include "cv/collected_triggers.h"
#include "cv/connection_panel.h"
#include "cv/events.h"
#include "cv/fake_game_thread.h"
#include "cv/fake_settings_editor.h"
#include "cv/flow.h"
#include "cv/grants.h"
#include "cv/partner.h"
#include "cv/pickups.h"
#include "cv/pointer_receiver.h"
#include "cv/save.h"
#include "cv/save_record.h"
#include "cv/settings_editor.h"
#include "support/fake_host.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap {
namespace {

namespace fs = std::filesystem;
namespace archipelago = gml::archipelago;
using aptest::ConnectUnbound;
using aptest::ConsentTo;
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
    {"data_version", 3},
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

void SeedUnboundLog(const fs::path& saves, const std::string& save_id,
                    std::initializer_list<int64_t> checks) {
  fs::create_directories(saves / "archipelago");
  archipelago::CheckLog log;
  REQUIRE(log.Open(saves / "archipelago" / archipelago::CheckLog::UnboundFileName(save_id),
                   {.seed = {}, .slot_name = {}, .save_id = save_id}) ==
          archipelago::CheckLog::OpenResult::kCreated);
  for (const auto location : checks) {
    REQUIRE(log.AppendCheck(location, "2026-12-31T00:00:00Z", "test"));
  }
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
    REQUIRE(fake::WaitUntil([] {
      Tick();
      return !game->notices.empty();
    }));
    TakeAdd4();
    for (int tick = 0; tick < 40; ++tick) Tick();
    CHECK_EQ(server.Count("Connect"), 0);
    CHECK_EQ(server.Count("LocationScouts"), 0);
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
  const auto unbound = archipelago::SaveBinding::Create();
  SeedUnboundLog(saves, unbound.save_id, {kAdd4});
  REQUIRE(ap::Start(saves));
  auto record = cv::EncodeSaveRecord(kSlot, unbound.Encode());
  REQUIRE(record);
  EnterBound(*record);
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
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(server.Count("Connect"), 0);  // the rig is asked for only by the player
  ConnectUnbound(server.Url());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > 0 && server.OpenConnections() == 0;
  }));
  test::OnGameThread([](ue::GameThread token) { CHECK_FALSE(ap::PendingBindOffer(token)); });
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
    for (int tick = 0; tick < 20; ++tick) Tick();
    if (compatible) {
      ConsentTo(server.Url());
    } else {
      ConnectUnbound(server.Url());
    }
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      (void)Save();
      return server.Count("Connect") > 0 &&
             (compatible ? Live().Bound() : server.OpenConnections() == 0);
    }));
    if (!compatible) {
      test::OnGameThread([](ue::GameThread token) { CHECK_FALSE(ap::PendingBindOffer(token)); });
    }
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
                                   {"data_version", 3},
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
    const auto preview = ap::ReadStatsPreview(token);
    CHECK(preview.tint == cv::PanelTint::kGreen);
    CHECK(preview.text.starts_with(u"Archipelago   ·   Online    |    Slot   Vein\nSeed   "));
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
      const auto refused = ap::ReadStatsPreview(token);
      CHECK(refused.text.starts_with(u"Archipelago   ·   Offline"));
      CHECK(refused.tint == cv::PanelTint::kRed);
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
      // The client now distinguishes a completed manual stop from a gap between retries.
      const auto stopped = ap::ReadStatsPreview(token);
      CHECK(stopped.text.starts_with(u"Archipelago   ·   Offline"));
      CHECK_EQ(stopped.tint, cv::PanelTint::kRed);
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

// Fake native hit testing and capture. Exercise the real receiver, menu policy
// and request adapter together against the two in-process servers.
ap::MenuEffect ClickSetting(cv::PointerReceiver& mouse, ap::InventoryMenu& menu,
                            ap::MenuTarget target) {
  constexpr cv::PointerOwner kOwner{.generation = 7, .selection = 1, .focus = 2};
  const cv::PointerHit hit{
      .owner = kOwner, .control = static_cast<uint64_t>(target), .modal = menu.View().dimmed};
  const auto down = mouse.Down(cv::PointerButton::kPrimary, hit);
  REQUIRE(down.consumed);
  REQUIRE(down.capture == cv::PointerCapture::kAcquire);
  REQUIRE(down.action == cv::PointerAction::kPress);
  REQUIRE(menu.Press(target, {.selection = kOwner.selection, .focus = kOwner.focus}));

  const auto up = mouse.Up(cv::PointerButton::kPrimary, hit, true);
  REQUIRE(up.consumed);
  REQUIRE(up.capture == cv::PointerCapture::kRelease);
  REQUIRE(up.action == cv::PointerAction::kRelease);
  return menu.Release(target);
}

TEST_CASE("inventory dialog hands each confirmed action to the displayed character once") {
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
    using enum ap::MenuTarget;
    ap::InventoryDialog dialog(token, 7);
    auto& menu = dialog.Input();
    cv::PointerReceiver mouse({.generation = 7, .selection = 1, .focus = 2});
    const auto click = [&](ap::MenuTarget target) { return ClickSetting(mouse, menu, target); };

    REQUIRE_EQ(menu.View().status, "AP Online");
    CHECK_EQ(menu.View().slot, "Vein");
    CHECK_FALSE(click(kSettings).ticket);
    REQUIRE(menu.View().dimmed);
    auto action = kReconnect;

    SUBCASE("only confirmed disconnect stops retries before connecting elsewhere") {
      CHECK_FALSE(click(kDisconnect).ticket);
      CHECK(menu.View().confirm_disconnect);
      CHECK_EQ(original.OpenConnections(), 1);
      const auto yes = click(kYes);
      REQUIRE(yes.ticket);
      const auto stop = dialog.Submit(token, 7, *yes.ticket, {});
      REQUIRE(stop);
      CHECK(stop->clear_drafts);
      CHECK(stop->action == kDisconnect);

      // The server can see the socket close before the menu sees the disconnect.
      const auto identity = ap::ReadMenuIdentity(token);
      const auto* bound = std::get_if<ap::BoundCharacter>(&identity);
      REQUIRE(bound != nullptr);
      REQUIRE(fake::WaitUntil([&] {
        Tick();
        return original.OpenConnections() == 0 &&
               ap::MenuServerStatus(token, *bound) == "Disconnected";
      }));
      CHECK_FALSE(dialog.Refresh(token, 7, ap::Retry::kStopped).clear_drafts);
      REQUIRE_EQ(menu.View().status, "AP Offline");
      action = kConnect;
    }

    const auto retry = action == kConnect ? ap::Retry::kStopped : ap::Retry::kUnknown;

    menu.SetServerPresent(true);
    const auto request = click(action);
    REQUIRE(request.ticket);
    auto generation = 7U;
    std::string endpoint = other.Url();
    bool reject = false;
    SUBCASE("owner replaced") {
      ++generation;
      reject = true;
    }
    SUBCASE("same save reloaded") {
      // Restore the same identity and link first. A temporary disconnect would
      // also cancel the request, masking a missing attachment generation check.
      Reload(carrier);
      REQUIRE(fake::WaitUntil([&] {
        Tick();
        return ap::ReadStatsPreview(token).tint == cv::PanelTint::kGreen;
      }));
      reject = true;
    }
    SUBCASE("unsafe session") {
      game->session_busy = true;
      reject = true;
    }
    SUBCASE("invalid edit") {
      endpoint = "ws://user@server";
      reject = true;
    }
    SUBCASE("valid edit") {}

    test::Logged().clear();
    const auto submitted = dialog.Submit(token, generation, *request.ticket,
                                         {.server = endpoint, .password = "sample-secret"}, retry);
    CHECK((!submitted || submitted->clear_drafts));
    const auto replay = dialog.Submit(token, generation, *request.ticket, {}, retry);
    REQUIRE(replay);
    CHECK_FALSE(replay->action);
    if (reject) {
      CHECK((!submitted || !submitted->action));
      CHECK_EQ(other.Connections(), 0);
      if (endpoint != other.Url()) {
        CHECK_FALSE(submitted);
        CHECK_EQ(menu.View().error, "Request rejected");
      } else {
        CHECK_FALSE(menu.View().dimmed);
      }
      return;
    }

    REQUIRE(submitted);
    REQUIRE(submitted->action == action);
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      return Connected(other);
    }));
    const auto requests = other.Commands("Connect");
    REQUIRE_EQ(requests.size(), 1);
    CHECK_EQ(requests.front().at("name"), "Vein");
    CHECK_EQ(requests.front().at("password"), "sample-secret");
    CHECK_FALSE(std::ranges::any_of(
        test::Logged(), [](const std::string& line) { return line.contains("sample-secret"); }));
    CHECK_EQ(game->table, carrier);
  });
}

// Independent native edges for the Settings adapter: each call is one pointer edge,
// paired by the real receiver before the policy and the request API see it.
struct SettingsMouse {
  ap::SettingsSession* session = nullptr;
  ue::GameThread token;
  ap::Retry retry = ap::Retry::kUnknown;
  cv::PointerOwner owner{.generation = 7, .selection = 1, .focus = 2};

  [[nodiscard]] cv::PointerHit Hit(ap::MenuTarget target) const {
    const bool modal = session->View().dimmed;
    const bool stock = target == ap::MenuTarget::kInventory || target == ap::MenuTarget::kDimmer;
    return {.owner = owner, .control = stock ? 0 : ap::SettingsControl(target), .modal = modal};
  }
  [[nodiscard]] cv::PointerReply Down(
      ap::MenuTarget target, cv::PointerButton button = cv::PointerButton::kPrimary) const {
    const auto reply = session->Down(token, button, Hit(target), retry);
    CHECK(reply.request);
    CHECK(reply.drafts);
    return reply.pointer;
  }
  [[nodiscard]] ap::SettingsReply Up(ap::MenuTarget target, bool captured = true,
                                     cv::PointerButton button = cv::PointerButton::kPrimary) const {
    return session->Up(token, button, Hit(target), captured, retry);
  }
  [[nodiscard]] ap::SettingsReply Click(ap::MenuTarget target) const {
    static_cast<void>(Down(target));
    return Up(target);
  }
};

// A Code Vein room on `server` with the bound character entered and connected.
cv::SaveRecord EnterSettingsRoom(const RuntimeFixture& fixture, fake::Server& server) {
  server.WithRoom(GeneratedRoom);
  AnswerWithSlotData(server, kExtraSlotData);
  const auto saves = InstallGenerated(fixture, server.Url());
  {
    std::ofstream config(fixture.root / "archipelago.cfg");
    config << "server=" << server.Url() << "\nslot=Vein\npassword=config-secret\n";
    REQUIRE(config.good());
  }
  test::Logged().clear();
  REQUIRE(ap::Start(saves));
  auto carrier = Carrier(kGeneratedSeed);
  EnterBound(carrier);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Connected(server);
  }));
  return carrier;
}

TEST_CASE("Stats actions dispatch configured requests for only the displayed attachment") {
  const RuntimeFixture fixture;
  fake::Server server;
  const auto carrier = EnterSettingsRoom(fixture, server);
  test::OnGameThread([&](ue::GameThread thread) {
    using enum cv::SettingsAction;
    using enum cv::ActionEvent;
    auto caption = ap::ReadStatsPreview(thread);
    REQUIRE(caption.actions);
    cv::PointerOwner owner{.generation = 7, .selection = 1, .focus = 2};
    const auto send = [&](cv::ActionEvent event, cv::SettingsAction action = kConnect) {
      return caption.actions(thread, {.owner = owner,
                                      .event = event,
                                      .target = action,
                                      .control = 1 + static_cast<uint64_t>(action),
                                      .batch = 1});
    };
    const auto click = [&](cv::SettingsAction action) {
      REQUIRE(send(kPressed, action));
      REQUIRE(send(kReleased, action));
      const auto clicked = send(kClicked, action);
      REQUIRE(clicked);
      return *clicked;
    };
    const auto view = send(kShow);
    REQUIRE(view);
    CHECK(view->disconnect);
    CHECK(view->reconnect);
    CHECK_FALSE(view->connect);
    CHECK_FALSE(view->message.contains(u"config-secret"));
    SUBCASE("one reconnect even on a duplicate click") {
      const auto sent = click(kReconnect);
      CHECK_EQ(sent.message, u"Request queued. Reopen Stats to refresh.");
      CHECK_FALSE(sent.reconnect);
      CHECK_FALSE(sent.message.contains(u"config-secret"));
      const auto duplicate = send(kClicked, kReconnect);
      REQUIRE(duplicate);
      CHECK_FALSE(duplicate->reconnect);
      CHECK_EQ(duplicate->message, sent.message);
      REQUIRE(fake::WaitUntil([&] {
        Tick();
        return server.Count("Connect") == 2;
      }));
      CHECK_EQ(server.Commands("Connect").back().at("password"), "config-secret");
    }
    SUBCASE("No leaves the socket alone, Yes allows a fresh Connect after teardown") {
      REQUIRE(click(kDisconnect).confirm_disconnect);
      REQUIRE(click(kNo).disconnect);
      REQUIRE(click(kDisconnect).confirm_disconnect);
      CHECK_EQ(server.OpenConnections(), 1);
      static_cast<void>(click(kYes));
      REQUIRE(send(kHide));
      // The server sees the socket close before the client's I/O thread finishes teardown.
      REQUIRE(fake::WaitUntil([&] {
        Tick();
        return server.OpenConnections() == 0 &&
               ap::ReadStatsPreview(thread).tint == cv::PanelTint::kRed;
      }));
      ++owner.generation;
      const auto reopened = send(kShow);
      REQUIRE(reopened);
      CHECK(reopened->connect);
      static_cast<void>(click(kConnect));
      REQUIRE(fake::WaitUntil([&] {
        Tick();
        return server.Count("Connect") == 2;
      }));
    }
    SUBCASE("a changed attachment or owner cannot finish the press") {
      REQUIRE(send(kPressed, kReconnect));
      REQUIRE(send(kReleased, kReconnect));
      SUBCASE("hide") { REQUIRE(send(kHide)); }
      SUBCASE("new menu") { ++owner.generation; }
      SUBCASE("unreadable character") { game->session_busy = true; }
      CHECK_FALSE(send(kClicked, kReconnect));
      CHECK_EQ(server.Connections(), 1);
    }
    CHECK_EQ(game->table, carrier);
  });
}

TEST_CASE("Settings acts only on a matched release and revalidates the bound character") {
  const RuntimeFixture fixture;
  fake::Server server;
  const auto carrier = EnterSettingsRoom(fixture, server);

  test::OnGameThread([&](ue::GameThread token) {
    using enum ap::MenuTarget;
    ap::SettingsSession session(token, {.generation = 7, .selection = 1, .focus = 2});
    SettingsMouse mouse{.session = &session, .token = token};
    REQUIRE_EQ(session.View().status, "AP Online");

    // A stock press dragged onto Settings stays stock and opens nothing.
    CHECK_FALSE(mouse.Down(kInventory).consumed);
    REQUIRE(mouse.Up(kSettings).request);
    CHECK_FALSE(session.View().dimmed);
    REQUIRE(mouse.Click(kSettings).request);
    REQUIRE(session.View().dimmed);
    CHECK_EQ(session.View().slot, "Vein");
    CHECK(session.View().disconnect);

    SUBCASE("a press on the dimmer released on Disconnect does nothing") {
      CHECK(mouse.Down(kDimmer).consumed);
      REQUIRE(mouse.Up(kDisconnect).request);
      CHECK_FALSE(session.View().confirm_disconnect);
      CHECK_EQ(server.OpenConnections(), 1);
    }
    SUBCASE("an edge from another owner retires the session") {
      mouse.owner.generation = 8;
      REQUIRE(mouse.Click(kDisconnect).request);
      CHECK(session.Retired());
      mouse.owner.generation = 7;
      REQUIRE(mouse.Click(kDisconnect).request);
      CHECK_FALSE(session.View().confirm_disconnect);
      CHECK_EQ(server.OpenConnections(), 1);
    }
    SUBCASE("an unsafe session refuses the confirmed disconnect") {
      REQUIRE(mouse.Click(kDisconnect).request);
      REQUIRE(session.View().confirm_disconnect);
      game->session_busy = true;
      REQUIRE(mouse.Click(kYes).request);
      CHECK_FALSE(session.View().dimmed);
      game->session_busy = false;
      for (int tick = 0; tick < 20; ++tick) Tick();
      CHECK_EQ(server.OpenConnections(), 1);
    }
    SUBCASE("one confirmed disconnect, then Connect only with stopped-retry evidence") {
      REQUIRE(mouse.Click(kDisconnect).request);
      REQUIRE(session.View().confirm_disconnect);
      CHECK(mouse.Down(kYes).consumed);
      REQUIRE(mouse.Up(kYes).request);
      // A second release of the same press is not a second activation.
      REQUIRE(mouse.Up(kYes).request);
      // The server can see the socket close before the menu sees the disconnect.
      const auto identity = ap::ReadMenuIdentity(token);
      const auto* bound = std::get_if<ap::BoundCharacter>(&identity);
      REQUIRE(bound != nullptr);
      REQUIRE(fake::WaitUntil([&] {
        Tick();
        return server.OpenConnections() == 0 &&
               ap::MenuServerStatus(token, *bound) == "Disconnected";
      }));
      CHECK_EQ(server.Connections(), 1);

      // Neither the click nor its acceptance says the client stopped retrying.
      REQUIRE(mouse.Click(kConnect).request);
      CHECK_EQ(session.View().status, "AP Unavailable");
      CHECK_FALSE(session.View().dimmed);

      mouse.retry = ap::Retry::kStopped;
      REQUIRE(mouse.Click(kSettings).request);
      REQUIRE_EQ(session.View().status, "AP Offline");
      REQUIRE(session.View().connect);
      test::Logged().clear();
      REQUIRE(mouse.Click(kConnect).request);
      REQUIRE(fake::WaitUntil([&] {
        Tick();
        return Connected(server);
      }));
      const auto requests = server.Commands("Connect");
      REQUIRE_EQ(requests.size(), 2);
      CHECK_EQ(requests.back().at("name"), "Vein");
      CHECK_EQ(requests.back().at("password"), "config-secret");
      CHECK_FALSE(std::ranges::any_of(
          test::Logged(), [](const std::string& line) { return line.contains("config-secret"); }));
      CHECK_FALSE(session.View().error.contains("secret"));
    }
    CHECK_EQ(game->table, carrier);
  });
}

// Opens Settings through one captured click and checks its native effects.
void OpenSettings(SettingsMouse& mouse) {
  const auto down = mouse.Down(ap::MenuTarget::kSettings);
  CHECK(down.consumed);
  CHECK(down.capture == cv::PointerCapture::kAcquire);
  CHECK(down.action == cv::PointerAction::kPress);
  const auto up = mouse.Up(ap::MenuTarget::kSettings);
  REQUIRE(up.request);
  CHECK(up.pointer.consumed);
  CHECK(up.pointer.capture == cv::PointerCapture::kRelease);
  CHECK(up.pointer.action == cv::PointerAction::kRelease);
  REQUIRE(mouse.session->View().dimmed);
}

// The editors the dialog would make and mount for each opening of the credentials, on fake
// natives that can read.
struct SettingsEditors {
  test::FakeNatives natives;
  int made = 0;

  SettingsEditors() { natives.readable = true; }
  [[nodiscard]] ap::SettingsSession::MakeEditor Make() {
    return [this](ue::GameThread thread) -> Result<cv::SettingsEditor> {
      ++made;
      auto editor = cv::SettingsEditor::Create(thread, natives, ue::Object(0x500));
      if (editor) CHECK(natives.Mount(*editor));
      return editor;
    };
  }
  // Box 0 is the first opening's server, box 1 its password, and so on.
  [[nodiscard]] static cv::EditorBox Box(int index) { return {.widget = {}, .index = index}; }
  [[nodiscard]] bool Editable(int index) const { return !natives.boxes.at(index).read_only; }
  [[nodiscard]] bool Placed(int index) const { return natives.Placed(Box(index)); }
};

bool LoggedAny(std::string_view text) {
  return std::ranges::any_of(test::Logged(),
                             [&](const std::string& line) { return line.contains(text); });
}

TEST_CASE("Settings native buttons require the same live control through release and click") {
  const RuntimeFixture fixture;
  fake::Server server;
  const auto carrier = EnterSettingsRoom(fixture, server);

  test::OnGameThread([&](ue::GameThread token) {
    using enum ap::ButtonEvent;
    using enum ap::MenuTarget;
    SettingsEditors editors;
    ap::SettingsSession session(token, {.generation = 7, .selection = 1, .focus = 2},
                                editors.Make());
    SettingsMouse mouse{.session = &session, .token = token};
    OpenSettings(mouse);
    ap::SettingsButton button{.owner = mouse.owner,
                              .target = kReconnect,
                              .control = 11,
                              .enabled = true,
                              .gate_closed = true};
    const auto send = [&](ap::ButtonEvent event, std::uint64_t batch) {
      const auto reply = session.Button(token, button, event, batch, mouse.retry);
      REQUIRE(reply.drafts);
      CHECK_FALSE(reply.pointer.consumed);
      CHECK(reply.pointer.capture == cv::PointerCapture::kNone);
      return reply.request;
    };
    SUBCASE("one completed gesture reads once even if Clicked repeats") {
      editors.natives.Type(SettingsEditors::Box(0), ue::ToUtf16(server.Url()));
      editors.natives.Type(SettingsEditors::Box(1), u"button-secret");
      REQUIRE(send(kPressed, 1));
      REQUIRE(send(kReleased, 2));
      CHECK_EQ(editors.natives.reads, 0);
      REQUIRE(send(kClicked, 2));
      REQUIRE(send(kClicked, 2));
      REQUIRE_EQ(editors.natives.reads, 2);
      REQUIRE(fake::WaitUntil([&] {
        Tick();
        return server.Connections() == 2 && server.Count("Connect") == 2 && Connected(server);
      }));
      CHECK_EQ(server.Commands("Connect").back().at("password"), "button-secret");
      CHECK_FALSE(LoggedAny("button-secret"));
      return;
    }
    SUBCASE("the confirmation buttons have their own gesture") {
      button.target = kDisconnect;
      REQUIRE(send(kPressed, 1));
      REQUIRE(send(kReleased, 1));
      CHECK_FALSE(session.View().confirm_disconnect);
      REQUIRE(send(kClicked, 1));
      REQUIRE(session.View().confirm_disconnect);
      button.control = 12;
      button.target = kNo;
      REQUIRE(send(kPressed, 2));
      REQUIRE(send(kReleased, 2));
      REQUIRE(send(kClicked, 2));
      CHECK_FALSE(session.View().confirm_disconnect);
      CHECK(session.View().reconnect);
    }
    SUBCASE("a release without a press") { REQUIRE(send(kReleased, 2)); }
    SUBCASE("Clicked before Released consumes the press") {
      REQUIRE(send(kPressed, 1));
      REQUIRE(send(kClicked, 2));
      REQUIRE(send(kReleased, 2));
    }
    SUBCASE("a later click cannot complete an earlier release") {
      REQUIRE(send(kPressed, 1));
      REQUIRE(send(kReleased, 1));
    }
    SUBCASE("a control disabled at press time") {
      button.enabled = false;
      REQUIRE(send(kPressed, 1));
      button.enabled = true;
      REQUIRE(send(kReleased, 2));
    }
    SUBCASE("the owner, control, view and gate must still hold") {
      REQUIRE(send(kPressed, 1));
      REQUIRE(send(kReleased, 2));
      SUBCASE("button replaced") { ++button.control; }
      SUBCASE("gate reopened") { button.gate_closed = false; }
      SUBCASE("session unavailable") { game->session_busy = true; }
      SUBCASE("owner replaced") { ++button.owner.generation; }
      SUBCASE("lost capture") { REQUIRE(session.CaptureLost(token)); }
      SUBCASE("teardown") { REQUIRE(session.Stop(token)); }
    }
    REQUIRE(send(kClicked, 2));
    CHECK_EQ(editors.natives.reads, 0);
    CHECK_EQ(server.Connections(), 1);
    CHECK_EQ(game->table, carrier);
  });
}

TEST_CASE("Settings keeps the pointer effects of a release the request API refuses") {
  const RuntimeFixture fixture;
  fake::Server server;
  const auto carrier = EnterSettingsRoom(fixture, server);

  test::OnGameThread([&](ue::GameThread token) {
    using enum ap::MenuTarget;
    using cv::PointerAction;
    using cv::PointerCapture;
    SettingsEditors editors;
    ap::SettingsSession session(token, {.generation = 7, .selection = 1, .focus = 2},
                                editors.Make());
    SettingsMouse mouse{.session = &session, .token = token};
    OpenSettings(mouse);
    {
      editors.natives.Type(SettingsEditors::Box(0), u"ws://user@server");
      editors.natives.Type(SettingsEditors::Box(1), u"x");
      REQUIRE(session.View().reconnect);
      static_cast<void>(mouse.Down(kReconnect));
      const auto refused = mouse.Up(kReconnect);
      CHECK_FALSE(refused.request);
      CHECK(refused.drafts);
      CHECK(refused.pointer.consumed);
      CHECK(refused.pointer.capture == PointerCapture::kRelease);
      CHECK(refused.pointer.action == PointerAction::kRelease);
      CHECK_EQ(session.View().error, "Request rejected");
      CHECK_EQ(server.Connections(), 1);
      CHECK_FALSE(LoggedAny("config-secret"));
    }
    CHECK_EQ(game->table, carrier);
  });
}

TEST_CASE("Settings hands its editors' drafts over once, on a matched Connect or Reconnect") {
  const RuntimeFixture fixture;
  fake::Server server;
  const auto carrier = EnterSettingsRoom(fixture, server);

  test::OnGameThread([&](ue::GameThread token) {
    using enum ap::MenuTarget;
    SettingsEditors editors;
    ap::SettingsSession session(token, {.generation = 7, .selection = 1, .focus = 2},
                                editors.Make());
    SettingsMouse mouse{.session = &session, .token = token};
    CHECK_EQ(editors.made, 0);
    OpenSettings(mouse);
    REQUIRE_EQ(editors.made, 1);
    CHECK(editors.Placed(0));
    CHECK(editors.Editable(0));
    CHECK(editors.Editable(1));
    CHECK(editors.natives.boxes.at(1).masked);
    REQUIRE(session.View().reconnect);
    const auto reconnected = [&](const std::string& password) {
      REQUIRE(fake::WaitUntil([&] {
        Tick();
        return server.Connections() == 2 && server.Count("Connect") == 2 && Connected(server);
      }));
      CHECK_EQ(server.Commands("Connect").back().at("password"), password);
    };
    test::Logged().clear();

    SUBCASE("typed drafts reach the request and nothing else") {
      editors.natives.Type(SettingsEditors::Box(0), ue::ToUtf16(server.Url()));
      editors.natives.Type(SettingsEditors::Box(1), u"typed-secret");
      const auto up = mouse.Click(kReconnect);
      REQUIRE(up.request);
      REQUIRE(up.drafts);
      CHECK_EQ(editors.natives.reads, 2);
      CHECK_FALSE(editors.Placed(0));
      CHECK_FALSE(editors.Placed(1));
      reconnected("typed-secret");
      CHECK_FALSE(LoggedAny("typed-secret"));
    }
    SUBCASE("without edits the request uses the saved endpoint") {
      REQUIRE(mouse.Click(kReconnect).request);
      CHECK_EQ(editors.natives.reads, 2);
      reconnected("config-secret");
    }
    SUBCASE("a password without a server is an edit, never the saved endpoint") {
      editors.natives.Type(SettingsEditors::Box(1), u"typed-secret");
      const auto up = mouse.Click(kReconnect);
      REQUIRE_FALSE(up.request);
      CHECK_FALSE(up.request.error().message.contains("secret"));
      CHECK_EQ(session.View().error, "Request rejected");
      for (int tick = 0; tick < 10; ++tick) Tick();
      CHECK_EQ(server.Connections(), 1);

      // The handoff cleared them, so the reset view made fresh ones.
      REQUIRE_EQ(editors.made, 2);
      CHECK(editors.Editable(2));
      // A drop with unknown retry keeps the error and the view, but not its editing.
      const auto identity = ap::ReadMenuIdentity(token);
      const auto* bound = std::get_if<ap::BoundCharacter>(&identity);
      REQUIRE(bound != nullptr);
      server.Drop();
      // The server can see the socket close before the menu sees the disconnect.
      REQUIRE(fake::WaitUntil([&] {
        Tick();
        return server.OpenConnections() == 0 &&
               ap::MenuServerStatus(token, *bound) == "Disconnected";
      }));
      REQUIRE(mouse.Click(kServer).request);
      REQUIRE(session.View().dimmed);
      REQUIRE_FALSE(session.View().edit_credentials);
      CHECK_FALSE(editors.Editable(2));
      CHECK_FALSE(editors.Editable(3));
    }
    SUBCASE("reading lost after the make leaves the editors read-only and live") {
      editors.natives.readable = false;
      CHECK(mouse.Click(kServer).drafts);
      CHECK(editors.Placed(0));
      CHECK_FALSE(editors.Editable(0));
      CHECK_FALSE(editors.Editable(1));
    }
    SUBCASE("failed editing never falls back to the saved endpoint") {
      editors.natives.Type(SettingsEditors::Box(0), ue::ToUtf16(server.Url()));
      editors.natives.Type(SettingsEditors::Box(1), u"typed-secret");
      const auto reconnect = [&] {
        const auto down =
            session.Down(token, cv::PointerButton::kPrimary, mouse.Hit(kReconnect), mouse.retry);
        CHECK(down.pointer.consumed);
        const auto up = mouse.Up(kReconnect);
        CHECK_FALSE(up.request);
        CHECK(up.pointer.consumed);
        CHECK(up.pointer.action == cv::PointerAction::kRelease);
        CHECK(up.pointer.capture == cv::PointerCapture::kRelease);
        CHECK_EQ(session.View().error, "Request rejected");
        return down.drafts;
      };
      const auto none_sent = [&] {
        for (int tick = 0; tick < 10; ++tick) Tick();
        CHECK_EQ(server.Connections(), 1);
        CHECK_EQ(editors.natives.reads, 0);
        CHECK_FALSE(LoggedAny("typed-secret"));
      };
      SUBCASE("a mask lost before the press, then a fresh opening") {
        editors.natives.boxes.at(1).masked = false;
        CHECK_FALSE(reconnect());
        none_sent();
        // The rejection cleared the view's drafts; the fresh editors' empty ones are honest.
        REQUIRE_EQ(editors.made, 2);
        REQUIRE(mouse.Click(kReconnect).request);
        reconnected("config-secret");
      }
      SUBCASE("a failed replacement cannot turn lost drafts into a configured reconnect") {
        editors.natives.readable = false;
        SUBCASE("mask lost on press") {
          editors.natives.boxes.at(1).masked = false;
          CHECK_FALSE(reconnect());
        }
        SUBCASE("reader unavailable at handoff") { CHECK(reconnect()); }

        REQUIRE_EQ(editors.made, 2);
        REQUIRE(session.View().reconnect);
        CHECK(reconnect());
        none_sent();
      }
      SUBCASE("a stale box that stays busy, and a later attempt") {
        editors.natives.stale[0] = true;
        editors.natives.busy[0] = true;
        CHECK_FALSE(reconnect());
        REQUIRE(session.View().reconnect);
        CHECK_FALSE(reconnect());
        CHECK_FALSE(session.CanDetach());
        CHECK_EQ(editors.made, 1);
        none_sent();
      }
      SUBCASE("a box busy through Back, then a reopened attempt") {
        editors.natives.busy[0] = true;
        REQUIRE(mouse.Click(kBack).request);
        // Each edge retries the busy clear and reports it; no fresh editor while it stands.
        CHECK_FALSE(
            session.Down(token, cv::PointerButton::kPrimary, mouse.Hit(kSettings), mouse.retry)
                .drafts);
        REQUIRE(mouse.Up(kSettings).request);
        CHECK_EQ(editors.made, 1);
        CHECK_FALSE(reconnect());
        none_sent();
      }
    }
    SUBCASE("a press dragged off Reconnect reads nothing") {
      CHECK(mouse.Down(kReconnect).consumed);
      REQUIRE(mouse.Up(kDisconnect).request);
      CHECK_EQ(editors.natives.reads, 0);
      CHECK(editors.Placed(0));
      CHECK(editors.Editable(0));
    }
    SUBCASE("Back clears without reading, and reopening makes fresh editors") {
      REQUIRE(mouse.Click(kBack).request);
      CHECK_FALSE(editors.Placed(0));
      CHECK_FALSE(editors.Placed(1));
      REQUIRE(mouse.Click(kSettings).request);
      CHECK_EQ(editors.made, 2);
      CHECK(editors.Placed(2));
      CHECK(editors.Editable(3));
      CHECK_EQ(editors.natives.reads, 0);
    }
    SUBCASE("a disconnect clears without reading, and its No reopens the credentials") {
      REQUIRE(mouse.Click(kDisconnect).request);
      CHECK_FALSE(editors.Placed(0));
      REQUIRE(mouse.Click(kNo).request);
      CHECK_EQ(editors.made, 2);
      CHECK(editors.Editable(2));
      CHECK_EQ(editors.natives.reads, 0);
    }
    CHECK_FALSE(LoggedAny("config-secret"));
    CHECK_EQ(game->table, carrier);
  });
}

TEST_CASE("Settings without an editor factory uses the saved endpoint") {
  const RuntimeFixture fixture;
  fake::Server server;
  const auto carrier = EnterSettingsRoom(fixture, server);

  test::OnGameThread([&](ue::GameThread token) {
    using enum ap::MenuTarget;
    // No factory is the deliberate configured-only dialog: no boxes, no drafts to lose.
    ap::SettingsSession session(token, {.generation = 7, .selection = 1, .focus = 2});
    const SettingsMouse mouse{.session = &session, .token = token};
    REQUIRE(mouse.Click(kSettings).drafts);
    REQUIRE(mouse.Click(kServer).request);
    REQUIRE(session.View().reconnect);
    REQUIRE(mouse.Click(kReconnect).request);
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      return server.Connections() == 2 && server.Count("Connect") == 2 && Connected(server);
    }));
    CHECK_EQ(server.Commands("Connect").back().at("password"), "config-secret");
    CHECK_EQ(game->table, carrier);
  });
}

TEST_CASE("Settings whose editor factory fails never uses the saved endpoint in its place") {
  const RuntimeFixture fixture;
  fake::Server server;
  const auto carrier = EnterSettingsRoom(fixture, server);

  test::OnGameThread([&](ue::GameThread token) {
    using enum ap::MenuTarget;
    SettingsEditors editors;
    SUBCASE("the password box is not created") { editors.natives.fail_create = 1; }
    SUBCASE("the password box loses its mask") { editors.natives.drop_mask = true; }
    SUBCASE("the natives cannot read") { editors.natives.readable = false; }
    ap::SettingsSession session(token, {.generation = 7, .selection = 1, .focus = 2},
                                editors.Make());
    const SettingsMouse mouse{.session = &session, .token = token};
    static_cast<void>(mouse.Down(kSettings));
    CHECK_FALSE(mouse.Up(kSettings).drafts);
    REQUIRE(mouse.Click(kServer).request);
    // One attempt per opening, and no box mounted.
    CHECK_EQ(editors.made, 1);
    CHECK_FALSE(std::ranges::any_of(editors.natives.boxes,
                                    [](const auto& box) { return box.second.placed; }));

    // Two attempts, both refused; the rejection's reset makes one more failed attempt.
    for (int attempt = 0; attempt < 2; ++attempt) {
      REQUIRE(session.View().reconnect);
      static_cast<void>(
          session.Down(token, cv::PointerButton::kPrimary, mouse.Hit(kReconnect), mouse.retry));
      const auto up =
          session.Up(token, cv::PointerButton::kPrimary, mouse.Hit(kReconnect), true, mouse.retry);
      CHECK_FALSE(up.request);
      CHECK(up.pointer.consumed);
      CHECK(up.pointer.action == cv::PointerAction::kRelease);
      CHECK_EQ(session.View().error, "Request rejected");
    }
    for (int tick = 0; tick < 10; ++tick) Tick();
    CHECK_EQ(server.Connections(), 1);

    // A fresh opening whose editors are made restores the empty-draft fallback.
    editors.natives.fail_create.reset();
    editors.natives.drop_mask = false;
    editors.natives.readable = true;
    REQUIRE(mouse.Click(kBack).request);
    REQUIRE(mouse.Click(kSettings).request);
    REQUIRE(mouse.Click(kReconnect).request);
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      return server.Connections() == 2 && server.Count("Connect") == 2 && Connected(server);
    }));
    CHECK_EQ(server.Commands("Connect").back().at("password"), "config-secret");
    CHECK_EQ(game->table, carrier);
  });
}

TEST_CASE("Settings keeps its editors until both boxes leave their panels") {
  const RuntimeFixture fixture;
  fake::Server server;
  const auto carrier = EnterSettingsRoom(fixture, server);

  test::OnGameThread([&](ue::GameThread token) {
    using enum ap::MenuTarget;
    SettingsEditors editors;
    ap::SettingsSession session(token, {.generation = 7, .selection = 1, .focus = 2},
                                editors.Make());
    SettingsMouse mouse{.session = &session, .token = token};
    OpenSettings(mouse);

    SUBCASE("a busy box on stopping") {
      editors.natives.busy[0] = true;
      CHECK_FALSE(session.Stop(token));
      CHECK_FALSE(editors.Placed(1));
      CHECK_FALSE(session.CanDetach());
      editors.natives.busy.clear();
      REQUIRE(session.Stop(token));
    }
    SUBCASE("an edge from another owner") {
      mouse.owner.generation = 8;
      REQUIRE(mouse.Click(kServer).request);
      REQUIRE(session.Retired());
    }
    CHECK_FALSE(editors.Placed(0));
    CHECK_FALSE(editors.Placed(1));
    CHECK(session.CanDetach());
    CHECK_EQ(editors.made, 1);
    CHECK_EQ(editors.natives.reads, 0);
    CHECK_EQ(game->table, carrier);
  });
}

TEST_CASE("Settings retires its policy when a stock edge reports another owner") {
  const RuntimeFixture fixture;
  fake::Server server;
  const auto carrier = EnterSettingsRoom(fixture, server);

  test::OnGameThread([&](ue::GameThread token) {
    using enum ap::MenuTarget;
    ap::SettingsSession session(token, {.generation = 7, .selection = 1, .focus = 2});
    SettingsMouse mouse{.session = &session, .token = token};
    REQUIRE_EQ(session.View().status, "AP Online");

    SUBCASE("on a stock press") {
      mouse.owner.generation = 8;
      CHECK_FALSE(mouse.Down(kInventory).consumed);
    }
    SUBCASE("during a stock drag") {
      CHECK_FALSE(mouse.Down(kInventory).consumed);
      CHECK_FALSE(session.Retired());
      mouse.owner.generation = 8;
    }
    // The stock gesture keeps its release, even onto a control.
    const auto up = mouse.Up(kSettings);
    REQUIRE(up.request);
    CHECK_FALSE(up.pointer.consumed);
    CHECK(session.Retired());
    CHECK_EQ(session.View().status, "AP Unavailable");
    CHECK_EQ(session.View().character, "Unverified");

    mouse.owner.generation = 7;
    REQUIRE(mouse.Click(kSettings).request);
    CHECK_FALSE(session.View().dimmed);
    CHECK(session.CanDetach());
    CHECK_EQ(server.OpenConnections(), 1);
    CHECK_EQ(game->table, carrier);
  });
}

TEST_CASE("Settings keeps native capture through loss, mixed buttons and retirement") {
  const RuntimeFixture fixture;
  fake::Server server;
  const auto carrier = EnterSettingsRoom(fixture, server);

  test::OnGameThread([&](ue::GameThread token) {
    using enum ap::MenuTarget;
    using cv::PointerAction;
    using cv::PointerCapture;
    ap::SettingsSession session(token, {.generation = 7, .selection = 1, .focus = 2});
    SettingsMouse mouse{.session = &session, .token = token};
    OpenSettings(mouse);

    SUBCASE("capture loss mid-press retires and still drains the release") {
      REQUIRE(mouse.Down(kDisconnect).consumed);
      REQUIRE(session.CaptureLost(token));
      CHECK(session.Retired());
      CHECK_FALSE(session.View().dimmed);
      CHECK_FALSE(session.CanDetach());
      const auto late = mouse.Up(kDisconnect, false);
      CHECK(late.pointer.consumed);
      CHECK(late.pointer.action == PointerAction::kCancel);
      CHECK(late.pointer.capture == PointerCapture::kNone);
      CHECK(session.CanDetach());
    }
    SUBCASE("a second button cancels the press and capture ends with the last up") {
      REQUIRE(mouse.Down(kDisconnect).consumed);
      const auto second = mouse.Down(kDisconnect, cv::PointerButton::kSecondary);
      CHECK(second.consumed);
      CHECK(second.capture == PointerCapture::kNone);
      const auto first = mouse.Up(kDisconnect);
      CHECK(first.pointer.action == PointerAction::kCancel);
      CHECK(first.pointer.capture == PointerCapture::kNone);
      const auto last = mouse.Up(kDisconnect, true, cv::PointerButton::kSecondary);
      CHECK(last.pointer.consumed);
      CHECK(last.pointer.capture == PointerCapture::kRelease);
      CHECK_FALSE(session.View().confirm_disconnect);
      CHECK_FALSE(session.Retired());
    }
    SUBCASE("stopping with a held press drains it and then allows detach") {
      REQUIRE(mouse.Down(kDisconnect).consumed);
      REQUIRE(session.Stop(token));
      CHECK(session.Retired());
      CHECK_FALSE(session.View().dimmed);
      CHECK_FALSE(session.CanDetach());
      const auto drained = mouse.Up(kDisconnect);
      CHECK(drained.pointer.consumed);
      CHECK(drained.pointer.action == PointerAction::kCancel);
      CHECK(drained.pointer.capture == PointerCapture::kRelease);
      CHECK(session.CanDetach());
      // Once detachable, a stray stock up passes through.
      CHECK_FALSE(mouse.Up(kInventory).pointer.consumed);
    }
    for (int tick = 0; tick < 10; ++tick) Tick();
    CHECK_EQ(server.OpenConnections(), 1);
    CHECK_EQ(game->table, carrier);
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

  // A pickup no catalog location names, then UC4 before Add4: the same Awake MJ018 and flag, two
  // checks.
  Take("FieldTrigger_Item_C1");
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
  CHECK(game->pickup_labels.empty());
  CHECK_EQ(game->grants, 0);

  SUBCASE("a refused row is consumed once without a fallback popup") {
    game->reject_pickup_label = true;
  }
  SUBCASE("both rows reach the native stack without advancing a popup clock") {
    game->reject_pickup_label = false;
  }
  SUBCASE("detaching drops both unsubmitted rows") {
    Reload(Save());
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      return server.Count("Connect") >= 2;
    }));
    game->grant_ready = true;
    REQUIRE(fake::WaitUntil([] {
      Tick();
      return Applied(2);
    }));
    Settle();
    CHECK(game->pickup_labels.empty());
    CHECK(game->notices.empty());
    CHECK_EQ(game->grants, 2);
    return;
  }

  game->grant_ready = true;
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return Applied(2);
  }));
  Settle();

  CHECK(game->notices.empty());
  REQUIRE_EQ(game->pickup_labels, std::vector<std::string>{"Script's Bow", "Script's Hookshot"});
  CHECK_EQ(Count(kHeavyAxe), 2);
  CHECK_EQ(game->grants, 2);

  Reload(Save());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") >= 2 && Applied(2);
  }));
  Settle();
  CHECK_EQ(game->pickup_labels.size(), 2);
  CHECK(game->notices.empty());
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
  CHECK(game->pickup_labels.empty());
  CHECK(game->notices.empty());

  const auto attempts = server.Count("LocationChecks");
  Take("BP_FieldTriggerItem_Add4");
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("LocationChecks") > attempts;
  }));
  Settle();
  CHECK(Checked(server).empty());
  CHECK(game->pickup_labels.empty());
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
  CHECK(game->pickup_labels.empty());
  CHECK(game->notices.empty());

  SUBCASE("the same client reconnects") {}
  SUBCASE("a cold restart reads the pending log") { RestartOutbound(fixture, saves); }
  AnswerOutbound(server, hold);
  server.Start();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kUc4) && game->pickup_labels.size() == 2;
  }));
  CHECK(Checked(server).contains(kAdd4));
  CHECK_EQ(std::ranges::count(game->pickup_labels, "Script's Hookshot"), 1);
  CHECK_EQ(std::ranges::count(game->pickup_labels, "Script's Bow"), 1);

  // With the confirmed log, a fresh client and an older save both stay silent.
  const auto connects = server.Count("Connect");
  RestartOutbound(fixture, saves);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > connects;
  }));
  Settle();
  CHECK_EQ(game->pickup_labels.size(), 2);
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
  CHECK_EQ(game->pickup_labels.size(), 2);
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
  bool unbound = false;
  SUBCASE("the bound character is offline") {
    EnterBound(Carrier(kGeneratedSeed));
    SUBCASE("the same attachment reconnects") {}
    SUBCASE("only the files survive") { restart = true; }
  }
  SUBCASE("the character has yet to bind") {
    unbound = true;
    const auto binding = archipelago::SaveBinding::Create();
    SeedUnboundLog(saves, binding.save_id, {kUc4, kAdd4});
    const auto record = cv::EncodeSaveRecord(kSlot, binding.Encode());
    REQUIRE(record);
    EnterBound(*record);
    SUBCASE("the same attachment connects") {}
    SUBCASE("only the files survive") { restart = true; }
  }
  Settle();
  if (!unbound) {
    Take("FieldTrigger_Item_UC4");
    Take("BP_FieldTriggerItem_Add4");
    REQUIRE(fake::WaitUntil([] {
      Tick();
      return LoggedCheck(kUc4) && LoggedCheck(kAdd4);
    }));
  }
  CHECK(game->pickup_labels.empty());
  CHECK(game->notices.empty());
  CHECK_EQ(server.Count("LocationChecks"), 0);

  // Only Add4 is still missing when the client can first report the two takes.
  server.WithRoom([](fake::Room& room) { room.checked.insert(kUc4); });
  if (restart) RestartOutbound(fixture, saves);
  server.Start();
  if (unbound) ConsentTo(server.Url());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Sent(server, kUc4) && Checked(server).contains(kAdd4) &&
           std::ranges::contains(game->pickup_labels, "Script's Hookshot");
  }));
  Settle();
  CHECK_EQ(game->pickup_labels, std::vector<std::string>{"Script's Hookshot"});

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
  CHECK_EQ(game->pickup_labels, std::vector<std::string>{"Script's Hookshot"});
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
  // Keep AnswerOutbound installed through the package request that follows scouting.
  // The default server would answer it with an empty foreign item table.
  REQUIRE(fake::WaitUntil([&] {
    return server.Count("LocationScouts") > 0 &&
           CachedReward(saves, kGeneratedSeed, kUc4, "Bow", "Script");
  }));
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
  CHECK(game->pickup_labels.empty());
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
  CHECK(game->pickup_labels.empty());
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
  CHECK(game->pickup_labels.empty());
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
    CHECK(game->pickup_labels.empty());
    CHECK(game->notices.empty());
    hold = false;
    server.Start();
  }
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return !game->pickup_labels.empty();
  }));
  Settle();
  CHECK_EQ(game->pickup_labels, std::vector<std::string>{"Script's Hookshot"});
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
  CHECK(game->pickup_labels.empty());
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
  CHECK(game->pickup_labels.empty());
  CHECK(game->notices.empty());
  game->session_busy = false;
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return !game->pickup_labels.empty();
  }));
  Settle();
  CHECK_EQ(game->pickup_labels, std::vector<std::string>{"Bartholomew_1234's Hookshot"});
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
  CHECK(game->pickup_labels.empty());
  CHECK(game->notices.empty());
  Take("BP_FieldTriggerItem_Add4");
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server).contains(kAdd4) && !game->pickup_labels.empty();
  }));
  Settle();
  CHECK_EQ(game->pickup_labels, std::vector<std::string>{"Script's Bow"});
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
  REQUIRE_EQ(game->notices.size(), 1);
  CHECK_EQ(game->notices.front(),
           "Archipelago: no checks in Online mode, bosses included. Quit to the title and "
           "choose Offline.");

  // An unknown mode is refused too, but isn't called Online.
  game->offline_known = false;
  Reload(Carrier(kGeneratedSeed));
  for (int tick = 0; tick < 5; ++tick) Tick();
  CHECK_EQ(Award(kAdd4Actor), cv::GroundAward::kRefuse);
  CHECK_FALSE(Reason(kAdd4Actor).contains(u"Online"));
  CHECK_EQ(game->notices.size(), 1);
  CHECK_EQ(OnlineNotices(), 1);

  // Back in Offline the same character attaches, with no Online reason left over.
  game->offline_known = true;
  game->offline = true;
  Reload(Carrier(kGeneratedSeed));
  for (int tick = 0; tick < 5; ++tick) Tick();
  CHECK_EQ(Award(kAdd4Actor), cv::GroundAward::kReplace);
  CHECK_EQ(OnlineNotices(), 1);
  CHECK_EQ(game->notices.size(), 1);
}

TEST_CASE("Online warning waits for a visible field and checks the load again before drawing") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.Stop();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
  game->offline = false;
  game->indicator_ready = false;  // The field HUD is still unavailable.
  EnterBound(Carrier(kGeneratedSeed));
  for (int tick = 0; tick < 75; ++tick) Tick();
  REQUIRE(game->notices.empty());
  CHECK_EQ(Award(kAdd4Actor), cv::GroundAward::kRefuse);

  bool warn = false;
  SUBCASE("opening the field once shows the warning once") { warn = true; }
  SUBCASE("the mode is no longer Online") { game->offline = true; }
  SUBCASE("unreadable mode") { game->offline_known = false; }
  SUBCASE("another load") {
    game->offline = true;
    Reload(Carrier(kGeneratedSeed));
  }
  SUBCASE("the player left for the title") { ToTitle(); }

  game->indicator_ready = true;
  for (int tick = 0; tick < 90; ++tick) Tick();
  CHECK_EQ(game->notices.size(), warn ? 1 : 0);
  CHECK_EQ(game->grants, 0);

  // A stale warning must not follow the player. A fresh Online load gets its own warning.
  game->offline_known = true;
  game->offline = false;
  for (int tick = 0; tick < 35; ++tick) Tick();
  CHECK_EQ(game->notices.size(), warn ? 1 : 0);
  Reload(Carrier(kGeneratedSeed));
  for (int tick = 0; tick < 35; ++tick) Tick();
  CHECK_EQ(game->notices.size(), warn ? 2 : 1);
  CHECK_EQ(game->grants, 0);
}

TEST_CASE("Online warning preserves a new character whose Offline save was already prepared") {
  const RuntimeFixture fixture;
  fake::Server server;
  server.Stop();
  REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));

  test::OnGameThread([](ue::GameThread token) {
    cv::Emit(token, {.data = cv::NewGame{}});
    const auto first = ap::BeforeSave(token, {.slot = -1, .async = true});
    REQUIRE(first);
    REQUIRE(first->attempt != 0);
    game->published_save_attempt = first->attempt;

    const auto prepared = game->table;
    game->offline = false;
    game->field = true;
    cv::Emit(token, {.data = cv::NewGameSaved{}});
    for (int tick = 0; tick < 5; ++tick) Tick();
    REQUIRE_EQ(game->notices.size(), 1);
    CHECK_EQ(game->notices.front(),
             "Archipelago: no checks in Online mode, bosses included. Quit to the title and "
             "choose Offline.");
    CHECK_EQ(game->table, prepared);
    CHECK_FALSE(ap::CharacterReady(token));
  });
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
  CHECK(game->notices.empty());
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

// The catalog's other five chests in check ID order (research/checks-rcu.md, "Ground items and
// chests"), each in its own slot after the first.
constexpr std::array<std::string_view, 5> kOtherChests{"BP_ItemBox3_1607", "BP_ItemBox4_2171",
                                                       "BP_ItemBox6_3891", "BP_ItemBox7_4718",
                                                       "BP_ItemBox_638"};

// The first chest's award the AP layer gave cv/ on the last tick; none without a rule. Every other
// chest has the same award in its own slot, as nothing here opens or collects one of them.
std::optional<cv::GroundAward> ChestAward() {
  const auto rule = game->chest_rules.front();
  for (std::size_t i = 0; i < kOtherChests.size(); ++i) {
    const auto& other = game->chest_rules.at(i + 1);
    CAPTURE(kOtherChests.at(i));
    REQUIRE_EQ(other.has_value(), rule.has_value());
    if (!other || !rule) continue;
    CHECK_EQ(other->level, "St02_Underpass_GameBP");
    CHECK_EQ(other->actor, kOtherChests.at(i));
    CHECK_EQ(other->award, rule->award);
  }
  if (!rule) return std::nullopt;
  CHECK_EQ(rule->level, "St02_Underpass_GameBP");
  CHECK_EQ(rule->actor, kChestActor);
  return rule->award;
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
  CHECK(game->pickup_labels.empty());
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
    CHECK(game->pickup_labels.empty());
    CHECK(game->notices.empty());
  } else {
    CHECK_EQ(game->pickup_labels, std::vector<std::string>{"Script's Hookshot"});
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
    CHECK_FALSE(game->chest_rules.front().value_or(cv::GroundRule{}).reason.empty());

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
    CHECK_FALSE(game->chest_rules.front());
  }

  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  REQUIRE(ap::Start(saves));  // no archipelago.cfg
  EnterBound(Carrier(kGeneratedSeed));
  for (int tick = 0; tick < 5; ++tick) Tick();
  CHECK_FALSE(game->chest_rules.front());
  // Without a config a withheld opening is no check and no error.
  test::Logged().clear();
  OpenChest();
  Tick();
  CHECK(test::Logged().empty());
}

// --- The partner option (ap/partner.h), against the decompiled Underground scenes
// (research/story-order.md, "Partner"): Oliver from e01300 to e01500, Louis from e01700 or e01806
// until e02100.

// --- The expanded catalog's placements (data/underground.json, research/checks-rcu.md).

// Every active check of a 34-check room, all for Script so no own-world item is given; the Coin
// only with `extra_pickups` (apworld/codevein/__init__.py).
void FullRoom(fake::Room& room, bool coin) {
  GeneratedRoom(room);
  for (int64_t id = 611000; id <= 611033; ++id) {
    if (id != kCoin || coin) room.locations[id] = {.item = kHeavyAxeItem, .receiver = 2};
  }
}

// The census's ground actors (research/checks-rcu.md), by level.
constexpr std::array<std::string_view, 26> kUndergroundGround{
    "FieldTrigger_Item_UC5",    "BP_FieldTriggerItem_Add1", "BP_FieldTriggerItem_Add2",
    "BP_FieldTriggerItem_Add3", "BP_FieldTriggerItem_Add4", "FieldTrigger_Item_C",
    "FieldTrigger_Item_C10",    "FieldTrigger_Item_C11_12", "FieldTrigger_Item_C12",
    "FieldTrigger_Item_C13",    "FieldTrigger_Item_C14",    "FieldTrigger_Item_C15",
    "FieldTrigger_Item_C16",    "FieldTrigger_Item_C2",     "FieldTrigger_Item_C3",
    "FieldTrigger_Item_C4",     "FieldTrigger_Item_C5",     "FieldTrigger_Item_C6",
    "FieldTrigger_Item_C7",     "FieldTrigger_Item_C8",     "FieldTrigger_Item_C9",
    "FieldTrigger_Item_R3",     "FieldTrigger_Item_UC2",    "FieldTrigger_Item_UC3",
    "FieldTrigger_Item_UC4",    "FieldTrigger_Item_UC6"};

void TakeAt(std::string_view level, std::string_view actor) {
  test::OnGameThread([&](ue::GameThread token) {
    cv::Emit(token, {.data = cv::PickupEvidence{.actor = std::string(actor),
                                                .level = std::string(level),
                                                .held = true,
                                                .persistent = true}});
  });
}

TEST_CASE("a 34-check room replaces every placement and reports each new kind once") {
  for (const bool coin : {false, true}) {
    CAPTURE(coin);
    const RuntimeFixture fixture;
    fake::Server server;
    AnswerWithSlotData(server, coin ? kExtraSlotData : kGeneratedSlotData);
    server.WithRoom([coin](fake::Room& room) { FullRoom(room, coin); });
    test::Logged().clear();
    const auto saves = InstallGenerated(fixture, server.Url());
    REQUIRE(ap::Start(saves));
    EnterBound(Carrier(kGeneratedSeed));
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      return Connected(server);
    }));
    Tick();
    // All 27 ground rules (UC7 past the arena among them) and all six chests are published; the
    // Coin is replaced only where it is a check: 33 checks without it, 34 with it.
    CHECK_EQ(game->ground_rules.size(), 27U);
    for (const auto actor : kUndergroundGround) {
      CAPTURE(actor);
      const auto expected =
          actor == kCoinActor && !coin ? cv::GroundAward::kVanilla : cv::GroundAward::kReplace;
      CHECK_EQ(Award(actor), expected);
    }
    CHECK_EQ(Award("FieldTrigger_Item_UC7"), cv::GroundAward::kReplace);
    const auto uc5 =
        std::ranges::find(game->ground_rules, "FieldTrigger_Item_UC5", &cv::GroundRule::actor);
    REQUIRE(uc5 != game->ground_rules.end());
    CHECK_EQ(uc5->level, "St02_St05_GameBP");
    CHECK_EQ(ChestAward(), cv::GroundAward::kReplace);

    // A new consumable on the Underground's level, the map on the passage's level and a veil
    // chest: one check each, nothing given here.
    TakeAt("St02_Underpass_GameBP", "FieldTrigger_Item_C12");
    TakeAt("St02_St05_GameBP", "FieldTrigger_Item_UC5");
    OpenChest(true, true, "BP_ItemBox3_1607");
    const std::set<int64_t> taken{611010, 611026, 611029};
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      return Checked(server) == taken;
    }));
    // A reload and a reconnect replay nothing.
    const auto connects = server.Count("Connect");
    HotReload(saves);
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      return server.Count("Connect") > connects && Connected(server);
    }));
    for (int tick = 0; tick < 20; ++tick) Tick();
    CHECK_EQ(Checked(server), taken);
    for (const int64_t location : taken) CHECK_EQ(SentChecks(location), 1);
    CHECK_EQ(game->grants, 0);
  }
}

TEST_CASE("a new placement taken offline waits in its own host block and is sent once") {
  const RuntimeFixture fixture;
  fake::Server server;
  AnswerWithSlotData(server, kGeneratedSlotData);
  server.WithRoom([](fake::Room& room) { FullRoom(room, false); });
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
  // The last placement in catalog order, bit 33, and a Blood Veil's chest.
  OpenChest(true, true, "BP_ItemBox_638");
  OpenChest(true, true, "BP_ItemBox4_2171");
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(
        test::Logged(), std::string("info: Archipelago: check 611030 queued for reconnect"));
  }));
  HotReload(saves);
  server.Start();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Checked(server) == std::set<int64_t>{611030, 611033};
  }));
  for (int tick = 0; tick < 20; ++tick) Tick();
  CHECK_EQ(Checked(server), (std::set<int64_t>{611030, 611033}));
  CHECK_EQ(SentChecks(611030), 0);
  CHECK_EQ(SentChecks(611033), 0);
}

TEST_CASE("a room the five-check preview generated is refused, its save and rewards untouched") {
  // data/README.md: data version 2 rooms are incompatible; play needs a fresh room and character.
  for (const bool seal : {false, true}) {
    CAPTURE(seal);
    const RuntimeFixture fixture;
    fake::Server server;
    fake::json preview = kGeneratedSlotData;
    preview["data_version"] = 2;
    preview["features"]["oliver_seal"] = seal;
    AnswerWithSlotData(server, preview);
    server.WithRoom([](fake::Room& room) {
      GroundRoom(room, false);
      // A Heavy Axe and the Seal (610004) that the room sent before.
      room.items = {Remote(0, 611001, kHeavyAxeItem), Remote(1, 611002, 610004)};
    });
    test::Logged().clear();
    REQUIRE(ap::Start(InstallGenerated(fixture, server.Url())));
    const auto carrier = Carrier(kGeneratedSeed);
    EnterBound(carrier);
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      return server.Count("Connect") > 0 && server.OpenConnections() == 0;
    }));
    for (int tick = 0; tick < 40; ++tick) Tick();
    // Taking a placement offers no check to it either.
    Take("FieldTrigger_Item_UC4");
    for (int tick = 0; tick < 40; ++tick) Tick();
    CHECK_EQ(server.Count("Connect"), 1);
    CHECK_EQ(game->grants, 0);
    CHECK_EQ(Count(kHeavyAxe), 0);
    CHECK(server.Commands("LocationChecks").empty());
    CHECK_EQ(game->table, carrier);
    CHECK(std::ranges::contains(test::Logged(),
                                std::string("error: Archipelago: the room's slot data does not "
                                            "match this mod version. Staying offline")));
  }
}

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

// How many times `line` was logged.
int64_t LoggedCount(std::string_view line) {
  return std::ranges::count(test::Logged(), std::string(line));
}

#ifdef CVAP_DEV
// The lines a development build logs for a set-aside: the calls it made, in order, and why a
// delayed destroy was not called.
constexpr std::string_view kYakumoReset =
    "info: Archipelago: called ResetBuddy for partner 1 (partner: none)";
constexpr std::string_view kNoticeCalled = "info: Archipelago: called the partner notice popup";
constexpr std::string_view kDestroyCalled =
    "info: Archipelago: called BuddyInstanceDestroy for the set-aside partner";
constexpr std::string_view kActorAbsent =
    "info: Archipelago: no BuddyInstanceDestroy call; the partner's actor was already absent";
constexpr std::string_view kPartnerChanged =
    "info: Archipelago: no BuddyInstanceDestroy call; the partner, player or field changed since "
    "ResetBuddy";
#endif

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
#ifdef CVAP_DEV
  const auto reset = std::ranges::find(test::Logged(), std::string(kYakumoReset));
  REQUIRE_NE(reset, test::Logged().end());
  const auto notice = std::find(reset, test::Logged().end(), std::string(kNoticeCalled));
  REQUIRE_NE(notice, test::Logged().end());
  CHECK_EQ(std::count(notice, test::Logged().end(), std::string(kDestroyCalled)), 1);
  CHECK_EQ(LoggedCount(kActorAbsent), 0);
  CHECK_EQ(LoggedCount(kPartnerChanged), 0);
#endif

  // A partner chosen later in the menu (a SetBuddy call) is set aside the same way.
  game->buddy = kYakumo;
  game->partner_instance = kPartnerActor;
  ++game->partner_changes;
  SettlePartner();
  CHECK_EQ(game->partner_resets, 2);
  CHECK_EQ(game->partner_destroys, 2);
  CHECK_EQ(game->partner_notices, 2);
}

TEST_CASE(
    "a title return and Continue set a saved chosen partner aside again and keep the story's") {
  const RuntimeFixture fixture;
  fake::Server server;
  EnterWithPartner(fixture, server, PartnerSlotData("none"), kYakumo);
  const cv::SaveRecord carrier = game->table;
  SettlePartner();
  REQUIRE_EQ(game->partner_resets, 1);

  // The player quits without a native save, so Continue loads a save that still holds a partner
  // and respawns it with no SetBuddy call. The title disconnects; the room's setting comes back
  // with the next connection. The mod logs a connection after it has read that connection's
  // options (OnConnected), so a new line and new scouts show the second handshake's setting
  // arrived; the first handshake's line and scouts don't count.
  constexpr std::string_view kConnectedLine = "info: Archipelago: connected as slot 1";
  ToTitle();
  const int64_t connections = LoggedCount(kConnectedLine);
  const auto scouts = server.Count("LocationScouts");
  REQUIRE_EQ(connections, 1);
  const auto continue_save = [&] {
    EnterBound(carrier);
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      return LoggedCount(kConnectedLine) > connections && server.Count("LocationScouts") > scouts;
    }));
    SettlePartner();
  };
  SUBCASE("a chosen partner") {
    game->buddy = kYakumo;
    game->partner_instance = kPartnerActor;
    continue_save();
    CHECK_EQ(game->partner_resets, 2);
    CHECK_EQ(game->partner_destroys, 2);
    CHECK_EQ(game->partner_notices, 2);
    CHECK_EQ(game->buddy, cv::kNoBuddy);
  }
  SUBCASE("the story's Oliver stays") {
    game->buddy = kOliver;
    game->partner_instance = kPartnerActor;
    continue_save();
    CHECK_EQ(game->partner_resets, 1);
    CHECK_EQ(game->partner_notices, 1);
    CHECK_EQ(game->buddy, kOliver);
    CHECK_EQ(game->partner_instance, kPartnerActor);
  }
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
#ifdef CVAP_DEV
  CHECK_EQ(LoggedCount(kPartnerChanged), 1);
  CHECK_EQ(LoggedCount(kActorAbsent), 0);
#endif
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
#ifdef CVAP_DEV
  CHECK_EQ(LoggedCount(kPartnerChanged), 1);
  CHECK_EQ(LoggedCount(kActorAbsent), 0);
  CHECK_EQ(LoggedCount(kDestroyCalled), 0);
#endif
}

TEST_CASE("a failed notice keeps the reset and the delayed removal and logs its error once") {
  const RuntimeFixture fixture;
  fake::Server server;
  game->fail_partner_notice = true;
  EnterWithPartner(fixture, server, PartnerSlotData("none"), kYakumo);
  SettlePartner();
  CHECK_EQ(game->partner_resets, 1);
  CHECK_EQ(game->partner_notices, 1);
  CHECK_EQ(game->partner_destroys, 1);
  CHECK_EQ(game->buddy, cv::kNoBuddy);
  CHECK_FALSE(game->partner_instance);
  CHECK_EQ(LoggedCount("error: checking the partner: popup refused"), 1);
#ifdef CVAP_DEV
  CHECK_EQ(LoggedCount(kYakumoReset), 1);
  CHECK_EQ(LoggedCount(kNoticeCalled), 0);
  CHECK_EQ(LoggedCount(kDestroyCalled), 1);
#endif
}

TEST_CASE("an unreadable field cancels partner removal without claiming a field change") {
  const RuntimeFixture fixture;
  fake::Server server;
  EnterWithPartner(fixture, server, PartnerSlotData("none"), kYakumo);
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return game->partner_resets == 1;
  }));

  game->underground.reset();
  SettlePartner();
  CHECK_EQ(game->partner_destroys, 0);
  CHECK_EQ(game->partner_instance, kPartnerActor);
#ifdef CVAP_DEV
  CHECK_EQ(LoggedCount("info: Archipelago: no BuddyInstanceDestroy call; field unavailable"), 1);
  CHECK_EQ(LoggedCount(kPartnerChanged), 0);
#endif
}

TEST_CASE("an actor already absent at the delayed removal gets no destroy call") {
  const RuntimeFixture fixture;
  fake::Server server;
  EnterWithPartner(fixture, server, PartnerSlotData("none"), kYakumo);
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return game->partner_resets == 1;
  }));
  // The game took the actor out after the reset by itself (W4 couldn't rule this out).
  game->partner_instance = ue::Object();
  SettlePartner();
  CHECK_EQ(game->partner_destroys, 0);
  CHECK_EQ(game->partner_resets, 1);
  CHECK_EQ(game->buddy, cv::kNoBuddy);
#ifdef CVAP_DEV
  CHECK_EQ(LoggedCount(kActorAbsent), 1);
  CHECK_EQ(LoggedCount(kPartnerChanged), 0);
  CHECK_EQ(LoggedCount(kDestroyCalled), 0);
#endif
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

// MultiServer 0.6.8 on_goal_achieved broadcasts the finishing team's slot to everyone.
fake::json GoalPacket(int team, int slot) {
  return {{"cmd", "PrintJSON"},
          {"type", "Goal"},
          {"team", team},
          {"slot", slot},
          {"data", {{{"text", "arbitrary server text"}}}}};
}

TEST_CASE("the goal notice waits for the server's own team and slot and a clear field") {
  const RuntimeFixture fixture;
  fake::Server server;
  ConnectOliver(fixture, server, 2);
  auto missing = GoalPacket(0, 1);
  missing.erase("team");
  auto chat = GoalPacket(0, 1);
  chat["type"] = "Chat";
  server.Send(fake::json::array({GoalPacket(1, 1), GoalPacket(0, 2), missing, chat}));

  // A subsequent check confirmation fences the preceding messages on the same socket.
  WinOliver();
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return GoalStatus(server) == kGoalStatus &&
           std::ranges::contains(test::Logged(),
                                 std::string("info: Archipelago: confirmed check 611003"));
  }));
  CHECK(game->notices.empty());

  // A clear field HUD does not imply grant eligibility (GrantTarget excludes the prologue).
  game->grant_ready = false;
  REQUIRE(game->indicator_ready);
  server.Send(fake::json::array({GoalPacket(0, 1), GoalPacket(0, 1)}));
  Take("BP_FieldTriggerItem_Add4");
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(test::Logged(),
                                 std::string("info: Archipelago: confirmed check 611000"));
  }));
  CHECK(game->notices.empty());

  game->slot = kSlot + 1;
  game->grant_ready = true;
  Settle();
  CHECK(game->notices.empty());

  // The player can be ready before the field indicator is available after the outro.
  game->slot = kSlot;
  game->indicator_ready = false;
  Settle();
  CHECK(game->notices.empty());
  game->indicator_ready = true;
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return !game->notices.empty();
  }));
  CHECK_EQ(game->notices, std::vector<std::string>{"Archipelago goal complete!"});
  CHECK_EQ(server.Count("StatusUpdate"), 1U);

  // A duplicate after the notice was shown cannot schedule another.
  server.Send(fake::json::array({GoalPacket(0, 1)}));
  server.Stop();
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return std::ranges::contains(test::Logged(), std::string("info: Archipelago: disconnected"));
  }));
  CHECK_EQ(game->notices, std::vector<std::string>{"Archipelago goal complete!"});
  CHECK_EQ(game->grants, 0);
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

  CHECK(game->notices.empty());
  server.Send(fake::json::array({GoalPacket(0, 1)}));
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return !game->notices.empty();
  }));
  CHECK_EQ(game->notices, std::vector<std::string>{"Archipelago goal complete!"});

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
                                  {"data_version", 3},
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
    incompatible["data_version"] = 2;  // a room the five-check preview generated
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
  for (int tick = 0; tick < 20; ++tick) Tick();
  ConsentTo(server.Url());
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
  CHECK(game->pickup_labels.empty());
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
  CHECK(game->pickup_labels.empty());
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
  CHECK(game->pickup_labels.empty());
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
  CHECK(game->pickup_labels.empty());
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

TEST_CASE("a failed trigger attempt is tried once more, logged once, and its retries resume") {
  const RuntimeFixture fixture;
  fake::Server server;
  const std::atomic<bool> hold = false;
  ConnectRemote(fixture, server, hold);
  CheckRemotely(server, {kAdd4});
  SettleHidden({std::string(kAdd4Actor)});

  // The next attempts fail after their work (cv/collected_triggers.h: a show refused, past which a
  // new placement is still hidden) with a busy trigger still to come back to.
  test::Logged().clear();
  game->trigger_failure = "injected show failure";
  game->triggers = cv::CollectedTriggers::kRetry;
  const int before = game->trigger_attempts;
  const auto failures = [] {
    return std::ranges::count(
        test::Logged(), std::string("error: hiding collected triggers: injected show failure"));
  };
  CheckRemotely(server, {kUc4});
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return failures() > 0;
  }));
  CHECK_EQ(Hidden(), std::set<std::string>{std::string(kAdd4Actor), std::string(kUc4Actor)});

  SUBCASE("still failing: one more attempt after the wait, then none") {
    for (int tick = 0; tick < 150; ++tick) Tick();
    Settle();
    CHECK_EQ(game->trigger_attempts - before, 2);
  }
  SUBCASE("recovered: the busy trigger's retries go on until it settles") {
    game->trigger_failure.reset();
    CHECK(fake::WaitUntil([&] {
      Tick();
      return game->trigger_attempts - before >= 3;
    }));
    game->triggers = cv::CollectedTriggers::kSettled;
    for (int tick = 0; tick < 60; ++tick) Tick();
    Settle();
    const int settled = game->trigger_attempts;
    for (int tick = 0; tick < 150; ++tick) Tick();
    Settle();
    CHECK_EQ(game->trigger_attempts, settled);
  }
  CHECK_EQ(failures(), 1);
}

// The collected triggers' failures the fake injects (aptest::Game::trigger_failure), logged.
int64_t TriggerFailures() {
  return LoggedCount("error: hiding collected triggers: injected show failure");
}

// Ticks until the collected triggers' first injected failure: it comes from the attempt a poll
// queued in that same tick, so the next poll and the retry's wait both end 31 ticks on.
void FailCollectedTriggers(fake::Server& server, const std::set<int64_t>& locations) {
  test::Logged().clear();
  game->trigger_failure = "injected show failure";
  CheckRemotely(server, locations);
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return TriggerFailures() > 0;
  }));
}

TEST_CASE("a set first seen by a queued retry gets its own retry after the old set's") {
  const RuntimeFixture fixture;
  fake::Server server;
  const std::atomic<bool> hold = false;
  ConnectRemote(fixture, server, hold);
  FailCollectedTriggers(server, {kAdd4, kUc4});
  const int first = game->trigger_attempts;
  for (int tick = 0; tick < 30; ++tick) Tick();
  REQUIRE_EQ(game->trigger_attempts, first);

  // The retry's tick: its poll sees the old set and queues the retry. Before the retry runs, a
  // take here drops Add4 from the set (CollectedElsewhere: this character's own kept take).
  test::OnGameThread(&ap::OnTick);
  TakeAdd4();
  test::RunJobs();
  REQUIRE_EQ(game->trigger_attempts, first + 1);
  CHECK_EQ(TriggerFailures(), 2);  // a new set's failure is logged

  // The new set's own retry, then none.
  for (int tick = 0; tick < 150; ++tick) Tick();
  Settle();
  CHECK_EQ(game->trigger_attempts, first + 2);
  CHECK_EQ(TriggerFailures(), 2);
}

TEST_CASE("a deferral between two same failures keeps the retry used and the failure logged") {
  const RuntimeFixture fixture;
  fake::Server server;
  const std::atomic<bool> hold = false;
  ConnectRemote(fixture, server, hold);
  FailCollectedTriggers(server, {kAdd4});
  const int first = game->trigger_attempts;

  // Not a quiet field: the retry, and any due after it, waits without touching a trigger.
  game->session_busy = true;
  for (int tick = 0; tick < 100; ++tick) Tick();
  REQUIRE_EQ(game->trigger_attempts, first);

  // Quiet again: the one retry fails the same way, unlogged, and nothing follows.
  game->session_busy = false;
  for (int tick = 0; tick < 150; ++tick) Tick();
  Settle();
  CHECK_EQ(game->trigger_attempts, first + 1);
  CHECK_EQ(TriggerFailures(), 1);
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
  CHECK(game->pickup_labels.empty());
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
  CHECK(game->pickup_labels.empty());
}

}  // namespace
}  // namespace cvap
