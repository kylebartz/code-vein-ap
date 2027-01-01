// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// An unbound character after its first save, on a later Load or Continue and after a decline.
// Only an explicit request connects it. Only the player's yes to the current offer binds it.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>

#include "doctest/doctest.h"
#include "gml/archipelago/check_log.h"
#include "gml/archipelago/items.h"

#include "ap/fake_runtime.h"
#include "ap/new_game.h"
#include "ap/rig.h"
#include "ap/save_binding.h"
#include "archipelago/tests/fake_server.h"
#include "base/error.h"
#include "cv/arena_gate.h"
#include "cv/events.h"
#include "cv/fake_game_thread.h"
#include "cv/flow.h"
#include "cv/pickups.h"
#include "cv/save.h"
#include "cv/save_record.h"
#include "ue/game_thread.h"

namespace cvap {
namespace {

namespace fs = std::filesystem;
namespace archipelago = gml::archipelago;
using aptest::AwaitOffer;
using aptest::ConnectUnbound;
using aptest::game;
using aptest::RuntimeFixture;
using aptest::Tick;

constexpr int64_t kOliverCheck = 611003;  // data/catalog.json, oliver
constexpr int32_t kSlot = 1;

constexpr std::string_view kGeneratedSeed = "77777777777777777777";
constexpr int64_t kAdd4 = 611000;
// The apworld's slot data for the sample YAML (delivery_test.cc, apworld/codevein/__init__.py).
const fake::json kSlotData = {{"slot_data_version", 1},
                              {"data_version", 3},
                              {"goal", "oliver"},
                              {"features", {{"extra_pickups", false}, {"oliver_seal", false}}}};

void GeneratedRoom(fake::Room& room) {
  room.seed = std::string(kGeneratedSeed);
  room.game = "Code Vein";
  room.slot_name = "Vein";
  room.players = {{1, "Vein"}, {2, "Script"}};
  room.games = {{1, "Code Vein"}, {2, "Code Vein"}};
  room.locations[kAdd4] = {.item = 610001, .receiver = 2};
}

// Connected as the fake server answers it, with the slot data (delivery_test.cc's ConnectedReply).
fake::json ConnectedReply(fake::Server& server) {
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
  return fake::json::array({{{"cmd", "Connected"},
                             {"team", 0},
                             {"slot", 1},
                             {"players", players},
                             {"missing_locations", missing},
                             {"checked_locations", fake::json(room.checked)},
                             {"slot_data", kSlotData},
                             {"slot_info", slots},
                             {"hint_points", 0}}});
}

// A generated room on `server` that answers Connect with the apworld's slot data.
void Serve(fake::Server& server, std::string_view seed = kGeneratedSeed) {
  server.WithRoom([&](fake::Room& room) {
    GeneratedRoom(room);
    room.seed = std::string(seed);
  });
  server.SetHook([&server](fake::Conn& conn, const fake::json& command) {
    if (command.value("cmd", "") != "Connect") return false;
    conn.Send(ConnectedReply(server));
    return true;
  });
}

fs::path Install(const RuntimeFixture& fixture, const std::string& endpoint) {
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  std::ofstream config(fixture.root / "archipelago.cfg");
  config << "server=" << endpoint << "\nslot=Vein\n";
  REQUIRE(config.good());
  return saves;
}

// The delivery rig's config (checks=delivery-rig): its consent offers only the rig's Vein slot.
fs::path InstallRig(const RuntimeFixture& fixture, const std::string& endpoint) {
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  std::ofstream config(fixture.root / "archipelago.cfg");
  config << "server=" << endpoint << "\nslot=Vein\nchecks=delivery-rig\n";
  REQUIRE(config.good());
  return saves;
}

cv::SaveRecord Record(const archipelago::SaveBinding& binding) {
  auto record = cv::EncodeSaveRecord(kSlot, binding.Encode());
  REQUIRE(record);
  return *record;
}

std::optional<archipelago::SaveBinding> Live() {
  const auto encoded = cv::DecodeSaveRecord(kSlot, game->table);
  if (!encoded || !*encoded) return std::nullopt;
  return archipelago::SaveBinding::Decode(**encoded);
}

bool LiveBound() {
  const auto live = Live();
  return live && live->Bound();
}

void Load(const cv::SaveRecord& record) {
  test::OnGameThread([&](ue::GameThread token) { aptest::Enter(token, kSlot, record); });
}

void Ticks(int count) {
  for (int tick = 0; tick < count; ++tick) Tick();
}

std::optional<ap::BindOffer> Offer() {
  std::optional<ap::BindOffer> offer;
  test::OnGameThread([&](ue::GameThread token) { offer = ap::PendingBindOffer(token); });
  return offer;
}

std::optional<ap::BindOffer> Offer(const ap::BindRequest& request) {
  std::optional<ap::BindOffer> offer;
  test::OnGameThread([&](ue::GameThread token) { offer = ap::PendingBindOffer(token, request); });
  return offer;
}

std::optional<ap::BindOwner> Owner() {
  std::optional<ap::BindOwner> owner;
  test::OnGameThread([&](ue::GameThread token) { owner = ap::CurrentBindOwner(token); });
  return owner;
}

ap::BindOwner FormOwner() {
  const auto owner = Owner();
  REQUIRE(owner.has_value());
  return owner.value_or(ap::BindOwner{});
}

archipelago::SaveBinding LiveBinding() {
  const auto binding = Live();
  REQUIRE(binding.has_value());
  return binding.value_or(archipelago::SaveBinding{});
}

Result<ap::BindRequest> Submit(const ap::BindOwner& owner, const std::string& server,
                               const std::string& slot = "Vein") {
  Result<ap::BindRequest> result = Fail("not run");
  test::OnGameThread([&](ue::GameThread token) {
    result = ap::RequestUnboundConnection(token, owner, server, slot, "");
  });
  return result;
}

Result<void> Confirm(const ap::BindOffer& shown) {
  Result<void> result;
  test::OnGameThread([&](ue::GameThread token) { result = ap::ConfirmBindOffer(token, shown); });
  return result;
}

Result<void> Decline(const ap::BindOffer& shown) {
  Result<void> result;
  test::OnGameThread([&](ue::GameThread token) { result = ap::DeclineBindOffer(token, shown); });
  return result;
}

Result<void> Cancel(const ap::BindRequest& request) {
  Result<void> result;
  test::OnGameThread([&](ue::GameThread token) { result = ap::CancelBindRequest(token, request); });
  return result;
}

bool Ready() {
  bool ready = false;
  test::OnGameThread([&](ue::GameThread token) { ready = ap::CharacterReady(token); });
  return ready;
}

cv::GroundAward Add4Award() {
  const auto rule = std::ranges::find(
      game->ground_rules, std::string_view("BP_FieldTriggerItem_Add4"), &cv::GroundRule::actor);
  REQUIRE(rule != game->ground_rules.end());
  return rule->award;
}

bool Sent(const fake::Server& server, int64_t location) {
  return std::ranges::any_of(server.Commands("LocationChecks"), [&](const fake::json& command) {
    return std::ranges::contains(command["locations"], fake::json(location));
  });
}

// The new character's first native save in `slot`, verified (runtime_test.cc's FirstSave).
void CreateAndSave() {
  test::OnGameThread([](ue::GameThread token) {
    aptest::Enter(token, kSlot, {});
    Tick();
    game->field = false;
    cv::Emit(token, {.data = cv::NewGame{}});
    game->field = true;
    const auto first = ap::BeforeSave(token, {.slot = kSlot, .async = true});
    REQUIRE(first);
    REQUIRE(first->run);
    game->published_save_attempt = first->attempt;
    cv::Emit(token, {.data = cv::NewGameSaved{}});
  });
  Ticks(5);
}

bool LoggedUnbound(const RuntimeFixture& fixture, const std::string& save_id, int64_t location) {
  archipelago::CheckLog log;
  const auto dir = fixture.root / "SaveGames" / "archipelago";
  REQUIRE(log.Open(dir / archipelago::CheckLog::UnboundFileName(save_id),
                   {.seed = {}, .slot_name = {}, .save_id = save_id}) ==
          archipelago::CheckLog::OpenResult::kOpened);
  CHECK_FALSE(log.HasGoal());
  return log.HasCheck(location);
}

bool GoalSent(const fake::Server& server) {
  return std::ranges::any_of(server.Commands("StatusUpdate"), [](const fake::json& command) {
    return command.value("status", 0) == 30;
  });
}

// Oliver's final reward call with his award withheld by the guard (delivery_test.cc's WinOliver).
void WinOliverWithheld() {
  test::OnGameThread([](ue::GameThread token) {
    if (!game->boss_rule) {
      FAIL("Oliver must have a reward guard");
      return;
    }
    REQUIRE(game->boss_rule->keep_check(token));
    cv::Emit(token, {.data = cv::BossRewards{
                         .actor = "BP_BossArea_St02",
                         .level = "St02_Underpass_Enemy",
                         .package = "/Game/Environment/St02_Underpass/Maps/St02_Underpass_Enemy",
                         .area_id = "None",
                         .defeat_symbol = "Boss_St02",
                         .append_defeat_symbol = {},
                         .phase = 1,
                         .host = {{.article = "DA_WeaponArticle_Hammer_A_Col2",
                                   .count = 1,
                                   .gain_only_once = false,
                                   .once_symbol = {}}},
                         .guest = {},
                         .co_op_host = {},
                         .co_op_guest = {},
                         .award_withheld = true}});
  });
}

// No connection opens in `wait` of real time, ticking all along.
bool StaysUnconnected(const fake::Server& server, int connections,
                      std::chrono::milliseconds wait = std::chrono::milliseconds(1500)) {
  return !fake::WaitUntil(
      [&] {
        Tick();
        return server.Connections() > connections;
      },
      wait);
}

}  // namespace

TEST_CASE("a new character after its first save binds only on the player's yes to the offer") {
  const RuntimeFixture fixture;
  fake::Server server;
  Serve(server);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  CreateAndSave();
  // The gap between the first save and consent: no connection, checks refused in place.
  CHECK(StaysUnconnected(server, 0));
  CHECK_EQ(Add4Award(), cv::GroundAward::kRefuse);
  REQUIRE(Live().has_value());
  CHECK_FALSE(LiveBound());

  ConnectUnbound(server.Url());
  const auto offer = AwaitOffer();
  CHECK_EQ(offer.room.seed, kGeneratedSeed);
  CHECK_EQ(offer.room.slot, 1);
  CHECK_EQ(offer.room.slot_name, "Vein");
  CHECK_EQ(offer.unbound_checks, 0);
  Ticks(30);
  CHECK_EQ(Add4Award(), cv::GroundAward::kRefuse);  // an offer is no consent
  CHECK_FALSE(LiveBound());

  REQUIRE(Confirm(offer).has_value());
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return LiveBound();
  }));
  CHECK_EQ(LiveBinding().seed, kGeneratedSeed);
  CHECK_EQ(Add4Award(), cv::GroundAward::kReplace);
}

TEST_CASE("an existing unbound character on Load gets the same offer, never an automatic bind") {
  const RuntimeFixture fixture;
  fake::Server server;
  Serve(server);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  Load(Record(archipelago::SaveBinding::Create()));
  CHECK(StaysUnconnected(server, 0));
  ConnectUnbound(server.Url());
  const auto offer = AwaitOffer();
  Ticks(60);
  CHECK_FALSE(LiveBound());
  REQUIRE(Confirm(offer).has_value());
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return LiveBound();
  }));
}

TEST_CASE("the unbound form belongs to one verified attachment, even in the same native slot") {
  const RuntimeFixture fixture;
  fake::Server server;
  Serve(server);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  const auto first = archipelago::SaveBinding::Create();
  Load(Record(first));
  Ticks(5);
  const auto shown = FormOwner();
  CHECK_EQ(shown.save_id, first.save_id);

  SUBCASE("another live carrier before a load notification") {
    const auto replacement = Record(archipelago::SaveBinding::Create());
    const auto request = ConnectUnbound(server.Url());
    const auto offer = AwaitOffer();
    game->table = replacement;
    CHECK_FALSE(Owner().has_value());
    CHECK_FALSE(Offer(request).has_value());
    CHECK_FALSE(Offer().has_value());
    CHECK_FALSE(Submit(shown, server.Url()).has_value());
    CHECK_FALSE(Cancel(request).has_value());
    CHECK_FALSE(Decline(offer).has_value());
    CHECK_FALSE(Confirm(offer).has_value());
    CHECK_EQ(game->table, replacement);
    CHECK_EQ(server.Connections(), 1);
    return;
  }

  SUBCASE("the same character reloaded") { Load(Record(first)); }
  SUBCASE("another character loaded") { Load(Record(archipelago::SaveBinding::Create())); }
  Ticks(5);
  const auto current = FormOwner();
  CHECK_NE(current.generation, shown.generation);
  const auto request = ConnectUnbound(server.Url());
  const auto offer = AwaitOffer();
  CHECK_FALSE(Submit(shown, server.Url()).has_value());
  auto other = current;
  other.save_id = archipelago::SaveBinding::Create().save_id;
  CHECK_FALSE(Submit(other, server.Url()).has_value());
  CHECK_EQ(Offer(request), offer);
  REQUIRE(Confirm(offer).has_value());
  CHECK_FALSE(Owner().has_value());
  CHECK_EQ(server.Connections(), 1);
}

TEST_CASE("the waiting form can only see its own offer and Back ends at the offer") {
  const RuntimeFixture fixture;
  fake::Server server;
  Serve(server);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  Load(Record(archipelago::SaveBinding::Create()));
  Ticks(5);
  const auto first = ConnectUnbound(server.Url());
  const auto current = ConnectUnbound(server.Url());
  const auto offer = AwaitOffer();
  CHECK_FALSE(Offer(first).has_value());
  CHECK_EQ(Offer(current), offer);
  CHECK_FALSE(Cancel(current).has_value());
  CHECK_EQ(Offer(current), offer);
  REQUIRE(Decline(offer).has_value());
  CHECK_FALSE(Offer(current).has_value());
  CHECK_FALSE(LiveBound());

  const auto retry = ConnectUnbound(server.Url());
  const auto fresh = AwaitOffer();
  CHECK_EQ(Offer(retry), fresh);
  CHECK_FALSE(Offer(current).has_value());
  REQUIRE(Confirm(fresh).has_value());
  CHECK(LiveBound());
}

TEST_CASE("an unbound request refuses control characters in the slot name") {
  const RuntimeFixture fixture;
  fake::Server server;
  Serve(server);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  Load(Record(archipelago::SaveBinding::Create()));
  Ticks(5);
  const auto owner = FormOwner();
  for (const char control : {'\r', '\n', '\0'}) {
    const auto rejected = Submit(owner, server.Url(), std::string("V") + control + "ein");
    CHECK_FALSE(rejected.has_value());
  }
  CHECK_EQ(server.Connections(), 0);
  CHECK_FALSE(LiveBound());
}

TEST_CASE("a character outside Archipelago has no connection form owner") {
  const RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(fs::create_directories(saves));
  REQUIRE(ap::Start(saves));
  Load(Record(archipelago::SaveBinding::Create()));
  Ticks(5);
  CHECK_FALSE(Owner().has_value());
  CHECK_EQ(Add4Award(), cv::GroundAward::kVanilla);
}

TEST_CASE("a decline leaves the character unbound and retried only by an explicit request") {
  const RuntimeFixture fixture;
  fake::Server server;
  Serve(server);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  const auto record = Record(archipelago::SaveBinding::Create());
  Load(record);
  Ticks(5);
  const auto request = ConnectUnbound(server.Url());
  std::optional<ap::BindOffer> first;
  SUBCASE("declined while offered") {
    first = AwaitOffer();
    REQUIRE(Decline(*first).has_value());
  }
  SUBCASE("Back while waiting, before any offer") {
    // Synchronize the initial socket without polling the reply. Otherwise a late first
    // connection after Back can look like an automatic second attempt.
    REQUIRE(fake::WaitUntil([&] { return server.Count("Connect") == 1; }));
    REQUIRE(Cancel(request).has_value());
  }
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.OpenConnections() == 0;
  }));
  const int connections = server.Connections();
  CHECK(StaysUnconnected(server, connections));
  CHECK_FALSE(Offer().has_value());
  CHECK_FALSE(LiveBound());
  CHECK_EQ(game->table, record);  // nothing written
  CHECK_EQ(Add4Award(), cv::GroundAward::kRefuse);

  // A later load doesn't resubmit: the player asks again.
  Load(record);
  CHECK(StaysUnconnected(server, connections));
  ConnectUnbound(server.Url());
  const auto retry = AwaitOffer();
  if (first) {
    CHECK_NE(retry.proposal_id, first->proposal_id);
    CHECK_FALSE(Confirm(*first).has_value());  // the old UI's offer
  }
  CHECK_FALSE(LiveBound());
  REQUIRE(Confirm(AwaitOffer()).has_value());
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return LiveBound();
  }));
}

TEST_CASE("an offer from before a drop or a reload can't bind") {
  const RuntimeFixture fixture;
  fake::Server server;
  Serve(server);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  const auto record = Record(archipelago::SaveBinding::Create());
  Load(record);
  Ticks(5);
  ConnectUnbound(server.Url());
  const auto stale = AwaitOffer();
  SUBCASE("the connection dropped and came back") {
    server.Drop();
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      const auto fresh = Offer();
      return fresh && fresh->connection_id != stale.connection_id;
    }));
  }
  SUBCASE("the character was loaded again") { Load(record); }
  Ticks(30);
  CHECK_FALSE(Confirm(stale).has_value());
  Ticks(30);
  CHECK_FALSE(LiveBound());
}

TEST_CASE("a bound character still connects by itself and plays disconnected") {
  const RuntimeFixture fixture;
  fake::Server server;
  Serve(server);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  auto binding = archipelago::SaveBinding::Create();
  binding.seed = std::string(kGeneratedSeed);
  binding.slot = 1;
  binding.slot_name = "Vein";
  Load(Record(binding));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > 0;
  }));
  CHECK_EQ(Add4Award(), cv::GroundAward::kReplace);
  CHECK_FALSE(Offer().has_value());
  server.Stop();
  Ticks(30);
  CHECK_EQ(Add4Award(), cv::GroundAward::kReplace);
}

TEST_CASE("a room the character can't bind to is declined without an offer") {
  const RuntimeFixture fixture;
  fake::Server server;
  SUBCASE("the rig under a generated room config") { Serve(server, ap::kRigSeed); }
  SUBCASE("the unbound marker as a generated seed") { Serve(server, "-"); }
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  Load(Record(archipelago::SaveBinding::Create()));
  Ticks(5);
  ConnectUnbound(server.Url());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connect") > 0 && server.OpenConnections() == 0;
  }));
  Ticks(60);
  CHECK_FALSE(Offer().has_value());
  CHECK_FALSE(LiveBound());
}

TEST_CASE(
    "evidence kept before attachment is neither dropped nor granted, and sent after consent") {
  const RuntimeFixture fixture;
  fake::Server server;
  Serve(server);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  // Add4 taken while the new character's slot was unknown (runtime_test.cc's provisional case).
  test::OnGameThread([](ue::GameThread token) {
    aptest::Enter(token, kSlot, {});
    Tick();
    game->field = false;
    cv::Emit(token, {.data = cv::NewGame{}});
    game->field = true;
    game->slot_known = false;
    cv::Emit(token, {.data = cv::PickupEvidence{.actor = "BP_FieldTriggerItem_Add4",
                                                .level = "St02_Underpass_GameBP",
                                                .held = true,
                                                .persistent = true}});
    game->slot_known = true;
    const auto first = ap::BeforeSave(token, {.slot = kSlot, .async = true});
    REQUIRE(first);
    game->published_save_attempt = first->attempt;
    cv::Emit(token, {.data = cv::NewGameSaved{}});
  });
  Ticks(30);
  CHECK_EQ(game->grants, 0);
  CHECK_FALSE(Sent(server, kAdd4));
  ConnectUnbound(server.Url());
  const auto offer = AwaitOffer();
  // Kept in the host, not the unbound log: it goes to the room only after the yes.
  CHECK_EQ(offer.unbound_checks, 0);
  REQUIRE(Confirm(offer).has_value());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Sent(server, kAdd4);
  }));
}

TEST_CASE("a stale window's No or Back leaves the newer offer or request alone") {
  const RuntimeFixture fixture;
  fake::Server server;
  Serve(server);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  Load(Record(archipelago::SaveBinding::Create()));
  Ticks(5);
  SUBCASE("No to an offer from before a drop") {
    ConnectUnbound(server.Url());
    const auto stale = AwaitOffer();
    server.Drop();
    std::optional<ap::BindOffer> newer;
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      newer = Offer();
      return newer && newer->proposal_id != stale.proposal_id;
    }));
    CHECK_FALSE(Decline(stale).has_value());
    CHECK_EQ(Offer(), newer);
    REQUIRE(Confirm(*newer).has_value());
  }
  SUBCASE("Back from an earlier request's waiting window") {
    const auto earlier = ConnectUnbound(server.Url());
    ConnectUnbound(server.Url());
    CHECK_FALSE(Cancel(earlier).has_value());
    REQUIRE(Confirm(AwaitOffer()).has_value());
  }
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return LiveBound();
  }));
}

TEST_CASE("a committed proposal cannot enable play after carrier publication fails") {
  const RuntimeFixture fixture;
  fake::Server server;
  Serve(server);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  Load(Record(archipelago::SaveBinding::Create()));
  Ticks(5);
  ConnectUnbound(server.Url());
  const auto shown = AwaitOffer();
  SUBCASE("write fails") { game->fail_write = true; }
  SUBCASE("verification fails") { game->fail_readback = true; }
  CHECK_FALSE(Confirm(shown).has_value());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.OpenConnections() == 0;
  }));
  Ticks(60);
  CHECK_FALSE(Ready());
  CHECK_FALSE(Offer().has_value());
  CHECK_FALSE(Confirm(shown).has_value());
  CHECK_EQ(Add4Award(), cv::GroundAward::kRefuse);
  CHECK_EQ(game->grants, 0);
  CHECK_EQ(server.Count("LocationChecks"), 0);
}

TEST_CASE("a yes whose merge fails republishes the same unbound carrier and can be retried") {
  const RuntimeFixture fixture;
  fake::Server server;
  Serve(server);
  const auto saves = Install(fixture, server.Url());
  REQUIRE(ap::Start(saves));
  const auto unbound = archipelago::SaveBinding::Create();
  Load(Record(unbound));
  Ticks(5);
  ConnectUnbound(server.Url());
  const auto offer = AwaitOffer();

  // The unbound log turns unreadable before the merge (archipelago/SPEC.md, "Binding a save").
  const auto log = saves / "archipelago" / archipelago::CheckLog::UnboundFileName(unbound.save_id);
  REQUIRE(fs::exists(log));
  std::string original;
  {
    std::ifstream in(log, std::ios::binary);
    original.assign(std::istreambuf_iterator<char>(in), {});
  }
  {
    std::ofstream out(log, std::ios::binary | std::ios::trunc);
    out << "not a check log\n";
  }
  CHECK_FALSE(Confirm(offer).has_value());
  Ticks(5);
  const auto after = LiveBinding();  // readable, not left invalidated
  CHECK_EQ(after.save_id, unbound.save_id);
  CHECK_FALSE(after.Bound());
  CHECK(Ready());  // the snapshot isn't blocked
  CHECK_EQ(Add4Award(), cv::GroundAward::kRefuse);

  {
    std::ofstream out(log, std::ios::binary | std::ios::trunc);
    out << original;
  }
  ConnectUnbound(server.Url());
  REQUIRE(Confirm(AwaitOffer()).has_value());
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return LiveBound();
  }));
  CHECK_EQ(LiveBinding().save_id, unbound.save_id);
}

TEST_CASE("Back from a request that already bound leaves the bound character connected") {
  const RuntimeFixture fixture;
  fake::Server server;
  Serve(server);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  Load(Record(archipelago::SaveBinding::Create()));
  Ticks(5);
  const auto request = ConnectUnbound(server.Url());
  REQUIRE(Confirm(AwaitOffer()).has_value());
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return LiveBound();
  }));
  CHECK_FALSE(Cancel(request).has_value());
  Ticks(30);
  CHECK(LiveBound());
  CHECK_EQ(server.OpenConnections(), 1);
  CHECK_EQ(Add4Award(), cv::GroundAward::kReplace);
}

TEST_CASE("a failed re-submit before the handshake ends the earlier request, which can't offer") {
  const RuntimeFixture fixture;
  fake::Server server;
  Serve(server);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  Load(Record(archipelago::SaveBinding::Create()));
  Ticks(5);
  const auto earlier = ConnectUnbound(server.Url());
  const auto owner = FormOwner();
  const auto resubmit = Submit(owner, "not a server");
  CHECK_FALSE(resubmit.has_value());
  CHECK_FALSE(fake::WaitUntil(
      [] {
        Tick();
        return Offer().has_value();
      },
      std::chrono::milliseconds(1500)));
  CHECK_FALSE(Cancel(earlier).has_value());
  CHECK_FALSE(LiveBound());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.OpenConnections() == 0;
  }));
  ConnectUnbound(server.Url());
  REQUIRE(Confirm(AwaitOffer()).has_value());
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return LiveBound();
  }));
}

// A connected load can't reach an unbound character: unloading the bound one disconnects it
// (Detach), so the unbound character starts unconnected and waits for the player's request.
TEST_CASE("loading an unbound character after a connected bound one offers nothing by itself") {
  const RuntimeFixture fixture;
  fake::Server server;
  Serve(server);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  auto bound = archipelago::SaveBinding::Create();
  bound.seed = std::string(kGeneratedSeed);
  bound.slot = 1;
  bound.slot_name = "Vein";
  Load(Record(bound));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.Count("Connected") > 0 || server.Count("Connect") > 0;
  }));
  Ticks(30);

  Load(Record(archipelago::SaveBinding::Create()));
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return server.OpenConnections() == 0;
  }));
  const int connections = server.Connections();
  CHECK(StaysUnconnected(server, connections));
  CHECK_FALSE(Offer().has_value());
  CHECK_FALSE(LiveBound());
  CHECK_EQ(Add4Award(), cv::GroundAward::kRefuse);
  ConnectUnbound(server.Url());
  REQUIRE(Confirm(AwaitOffer()).has_value());
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return LiveBound();
  }));
}

// The same character loaded again while its proposal is in flight (NewGameConsent's stale-offer
// case): Track keeps a proposal made for the same save, so only the library's answerability
// (Client::IsProposalCurrent) or the closed connection can hide it.
TEST_CASE("a proposal from before the same character was loaded again is never offered") {
  const RuntimeFixture fixture;
  fake::Server server;
  Serve(server);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  const auto record = Record(archipelago::SaveBinding::Create());
  Load(record);
  Ticks(5);
  ConnectUnbound(server.Url());
  std::optional<ap::BindOffer> before;
  SUBCASE("proposed but not yet polled") {
    // Client::OnSlotConnected emits the proposal and Connected before asking for scouts.
    REQUIRE(fake::WaitUntil([&] { return server.Count("LocationScouts") > 0; }));
  }
  SUBCASE("offered") { before = AwaitOffer(); }
  Load(record);
  CHECK_FALSE(Offer().has_value());
  CHECK_FALSE(fake::WaitUntil(
      [] {
        Tick();
        return Offer().has_value();
      },
      std::chrono::milliseconds(1500)));
  if (before) CHECK_FALSE(Confirm(*before).has_value());
  CHECK_FALSE(LiveBound());
  CHECK_EQ(Add4Award(), cv::GroundAward::kRefuse);

  const auto retry = ConnectUnbound(server.Url());
  const auto offer = AwaitOffer();
  if (before) CHECK_NE(offer.proposal_id, before->proposal_id);
  REQUIRE(Confirm(offer).has_value());
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return LiveBound();
  }));
  CHECK_FALSE(Cancel(retry).has_value());
}

// An incompatible room's proposal processed after a newer request's compatible one was polled:
// its decline and disconnect must not reach the newer proposal or its connection.
TEST_CASE("a late incompatible proposal leaves the newer request's offer and connection alone") {
  const RuntimeFixture fixture;
  fake::Server rig;
  Serve(rig, ap::kRigSeed);  // the rig's room under a generated room's config
  fake::Server generated;
  Serve(generated);
  REQUIRE(ap::Start(Install(fixture, generated.Url())));
  Load(Record(archipelago::SaveBinding::Create()));
  Ticks(5);

  // Both handshakes land before a Poll, so one batch holds the rig's proposal, then the newer.
  ConnectUnbound(rig.Url());
  REQUIRE(fake::WaitUntil([&] { return rig.Count("LocationScouts") > 0; }));
  ConnectUnbound(generated.Url());
  REQUIRE(fake::WaitUntil([&] { return generated.Count("LocationScouts") > 0; }));

  const auto offer = AwaitOffer();
  CHECK_EQ(offer.room.seed, std::string(kGeneratedSeed));
  Ticks(30);
  CHECK_EQ(Offer(), offer);
  CHECK_EQ(generated.OpenConnections(), 1);
  REQUIRE(Confirm(offer).has_value());
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return LiveBound();
  }));
  CHECK_EQ(LiveBinding().seed, std::string(kGeneratedSeed));
}

TEST_CASE(
    "under checks=delivery-rig the rig binds only on the player's yes, never a generated room") {
  const RuntimeFixture fixture;
  fake::Server rig;
  Serve(rig, ap::kRigSeed);
  fake::Server generated;
  Serve(generated);
  REQUIRE(ap::Start(InstallRig(fixture, rig.Url())));
  Load(Record(archipelago::SaveBinding::Create()));
  CHECK(StaysUnconnected(rig, 0));
  CHECK_EQ(Add4Award(), cv::GroundAward::kRefuse);

  ConnectUnbound(generated.Url());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return generated.Count("Connect") > 0 && generated.OpenConnections() == 0;
  }));
  Ticks(60);
  CHECK_FALSE(Offer().has_value());
  CHECK_FALSE(LiveBound());

  ConnectUnbound(rig.Url());
  const auto offer = AwaitOffer();
  CHECK_EQ(offer.room.seed, std::string(ap::kRigSeed));
  CHECK_EQ(offer.room.slot_name, "Vein");
  Ticks(60);
  CHECK_FALSE(LiveBound());
  REQUIRE(Confirm(offer).has_value());
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return LiveBound();
  }));
  CHECK_EQ(LiveBinding().seed, std::string(ap::kRigSeed));
  CHECK_EQ(Add4Award(), cv::GroundAward::kReplace);
}

// The mode is the config's when the consent is made: a restart with a changed config makes a
// new consent in the new mode.
TEST_CASE("a changed config's restart offers the rooms of its own mode") {
  const RuntimeFixture fixture;
  fake::Server rig;
  Serve(rig, ap::kRigSeed);
  const auto saves = InstallRig(fixture, rig.Url());
  REQUIRE(ap::Start(saves));
  const auto record = Record(archipelago::SaveBinding::Create());
  Load(record);
  Ticks(5);
  ConnectUnbound(rig.Url());
  const auto offer = AwaitOffer();
  CHECK_EQ(offer.room.seed, std::string(ap::kRigSeed));

  ap::Stop();
  {
    std::ofstream config(fixture.root / "archipelago.cfg");
    config << "server=" << rig.Url() << "\nslot=Vein\n";
    REQUIRE(config.good());
  }
  REQUIRE(ap::Start(saves));
  Load(record);
  Ticks(5);
  CHECK_FALSE(Confirm(offer).has_value());
  ConnectUnbound(rig.Url());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return rig.Count("Connect") > 1 && rig.OpenConnections() == 0;
  }));
  Ticks(60);
  CHECK_FALSE(Offer().has_value());
  CHECK_FALSE(LiveBound());
}

// A ground take while the pickup was refused is synthetic: the game kept the item.
TEST_CASE("a take reported while its pickup was refused logs, sends and grants nothing") {
  const RuntimeFixture fixture;
  fake::Server server;
  Serve(server);
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  const auto binding = archipelago::SaveBinding::Create();
  Load(Record(binding));
  Ticks(5);
  REQUIRE_EQ(Add4Award(), cv::GroundAward::kRefuse);
  test::OnGameThread([](ue::GameThread token) {
    cv::Emit(token, {.data = cv::PickupEvidence{.actor = "BP_FieldTriggerItem_Add4",
                                                .level = "St02_Underpass_GameBP",
                                                .held = true,
                                                .persistent = true}});
  });
  Ticks(30);
  CHECK_FALSE(LoggedUnbound(fixture, binding.save_id, kAdd4));
  ConnectUnbound(server.Url());
  const auto offer = AwaitOffer();
  CHECK_EQ(offer.unbound_checks, 0);
  REQUIRE(Confirm(offer).has_value());
  REQUIRE(fake::WaitUntil([] {
    Tick();
    return LiveBound();
  }));
  Ticks(60);
  CHECK_FALSE(Sent(server, kAdd4));
  CHECK_EQ(game->grants, 0);
}

// When Oliver's arena can't be closed his guard still withholds the
// award. The win then waits in the host (lost with the process) and reaches a room only after the
// player's yes: no check or goal in the unbound log or a room before it.
TEST_CASE("Oliver's withheld win before consent waits in the host for the yes") {
  const RuntimeFixture fixture;
  fake::Server server;
  Serve(server);
  server.WithRoom(
      [](fake::Room& room) { room.locations[kOliverCheck] = {.item = 610002, .receiver = 2}; });
  REQUIRE(ap::Start(Install(fixture, server.Url())));
  game->arena = cv::ArenaGate::kInFight;
  const auto binding = archipelago::SaveBinding::Create();
  const auto record = Record(binding);
  Load(record);
  Ticks(10);
  REQUIRE_FALSE(game->arena_closed);
  WinOliverWithheld();
  Ticks(30);
  SUBCASE("in place") {}
  SUBCASE("after a reload of the same character") {
    Load(record);
    Ticks(30);
  }
  SUBCASE("after a Back and a later request") {
    const auto request = ConnectUnbound(server.Url());
    REQUIRE(Cancel(request).has_value());
    REQUIRE(fake::WaitUntil([&] {
      Tick();
      return server.OpenConnections() == 0;
    }));
  }
  CHECK_FALSE(LoggedUnbound(fixture, binding.save_id, kOliverCheck));
  CHECK_FALSE(Sent(server, kOliverCheck));
  CHECK_FALSE(GoalSent(server));
  ConnectUnbound(server.Url());
  const auto offer = AwaitOffer();
  Ticks(60);
  CHECK_FALSE(Sent(server, kOliverCheck));
  CHECK_FALSE(GoalSent(server));
  REQUIRE(Confirm(offer).has_value());
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    return Sent(server, kOliverCheck) && GoalSent(server);
  }));
}

}  // namespace cvap
