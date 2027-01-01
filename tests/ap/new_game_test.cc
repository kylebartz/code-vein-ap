// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/new_game.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <iterator>
#include <random>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "doctest/doctest.h"
#include "gml/archipelago/client.h"
#include "gml/archipelago/items.h"
#include "gml/archipelago/session.h"

#include "archipelago/tests/client_test_access.h"
#include "archipelago/tests/fake_server.h"
#include "shared-data/shared_data.h"

namespace cvap {
namespace {

namespace archipelago = gml::archipelago;
namespace data = shared_data;
namespace ev = archipelago::event;
namespace fs = std::filesystem;
using Status = ap::NewGameConsentStatus;
using Operation = archipelago::ClientTestAccess::Operation;

struct TempDir {
  fs::path path;
  TempDir()
      : path(fs::temp_directory_path() /
             ("cvap-new-game-" + std::to_string(std::random_device{}()))) {
    fs::create_directories(path);
  }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;
  TempDir(TempDir&&) = delete;
  TempDir& operator=(TempDir&&) = delete;
  ~TempDir() {
    std::error_code ignored;
    fs::remove_all(path, ignored);
  }
};

// The slot data the generated catalog asks for (data/README.md, "Preview slot data contract"),
// from the catalog's own values, so a new data version needs no edit here.
fake::json GeneratedSlotData() {
  fake::json features = fake::json::object();
  for (const auto name : data::kFeatures) features[std::string(name)] = false;
  return {{"slot_data_version", 1},
          {"data_version", data::kDataVersion},
          {"goal", std::string(data::kGoal)},
          {"features", features}};
}

// Connected as the fake server sends it (archipelago/tests/fake_server.cc), with `slot_data`.
fake::json ConnectedReply(const fake::Room& room, const fake::json& slot_data) {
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
                             {"slot", room.slot},
                             {"players", players},
                             {"missing_locations", fake::json::array()},
                             {"checked_locations", fake::json::array()},
                             {"slot_data", slot_data},
                             {"slot_info", slots},
                             {"hint_points", 0}}});
}

// A room answering Connect with `slot_data` and refusing another slot name, as MultiServer does.
struct Room {
  explicit Room(fake::json data = GeneratedSlotData()) : slot_data(std::move(data)) {
    server.SetHook([this](fake::Conn& conn, const fake::json& command) {
      if (command.value("cmd", "") != "Connect") return false;
      const auto room = server.WithRoom([](const fake::Room& r) { return r; });
      if (command.value("name", "") != room.slot_name) return false;  // the default refusal
      conn.Send(ConnectedReply(room, slot_data));
      return true;
    });
  }

  fake::json slot_data;
  fake::Server server;
};

archipelago::Config MakeConfig(const fs::path& dir) {
  archipelago::Config config;
  config.game = "Test Game";
  config.mod_version = "test-1";
  config.check_log_dir = dir;
  return config;
}

// The runtime's frame: its one Poll hands every event to the consent, in order, and keeps them.
struct Game {
  explicit Game(const fs::path& dir) : client(MakeConfig(dir)) {}
  explicit Game(archipelago::Config config) : client(std::move(config)) {}
  Game(const fs::path& dir, ap::NewGameMode mode) : client(MakeConfig(dir)), consent(mode) {}
  Game(const fs::path& dir, std::function<void(Operation)> faults)
      : client(archipelago::ClientTestAccess::WithFaults(MakeConfig(dir), std::move(faults))) {}

  bool RunUntil(const std::function<bool()>& done,
                std::chrono::milliseconds timeout = std::chrono::seconds(10)) {
    const auto end = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < end) {
      Hand(client.Poll());
      if (done()) return true;
      // NOLINTNEXTLINE(bugprone-unsafe-functions) -- a game's frame: nothing to block on
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
  }
  // Long enough for a loopback answer that should not come.
  void Settle() {
    RunUntil([] { return false; }, std::chrono::milliseconds(300));
  }

  // Polls without handing the events over, for a test that steps between them.
  std::vector<archipelago::Event> Take(
      const std::function<bool(const std::vector<archipelago::Event>&)>& done) {
    std::vector<archipelago::Event> taken;
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!done(taken) && std::chrono::steady_clock::now() < end) {
      for (auto& event : client.Poll()) taken.push_back(std::move(event));
      // NOLINTNEXTLINE(bugprone-unsafe-functions) -- a game's frame: nothing to block on
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return taken;
  }
  void Hand(std::vector<archipelago::Event> batch) {
    for (auto& event : batch) {
      consent.Observe(client, event);
      events.push_back(std::move(event));
    }
  }

  void Connect(const fake::Server& server, const std::string& slot = "Player") {
    REQUIRE(client.RequestConnect(server.Url(), slot, "hunter2"));
  }

  template <typename Event>
  [[nodiscard]] std::size_t Count() const {
    std::size_t count = 0;
    for (const auto& event : events) {
      if (std::holds_alternative<Event>(event)) ++count;
    }
    return count;
  }
  template <typename Event>
  [[nodiscard]] const Event* Last() const {
    for (const auto& event : std::ranges::reverse_view(events)) {
      if (const auto* found = std::get_if<Event>(&event)) return found;
    }
    return nullptr;
  }
  [[nodiscard]] bool Unbound() const { return !client.Binding().Bound(); }

  archipelago::Client client;
  ap::NewGameConsent consent;
  std::vector<archipelago::Event> events;
};

template <typename Event>
bool Holds(const std::vector<archipelago::Event>& events) {
  return std::ranges::any_of(
      events, [](const archipelago::Event& event) { return std::holds_alternative<Event>(event); });
}

// A new character after its first normal save: loaded, unbound and tracked.
archipelago::SaveBinding NewCharacter(Game& game) {
  auto binding = archipelago::SaveBinding::Create();
  game.client.LoadSave(binding);
  REQUIRE(game.consent.Track(game.client, binding.save_id));
  return binding;
}

ap::BindOffer Offered(Game& game) {
  REQUIRE(game.RunUntil([&] { return game.consent.Offer(game.client).has_value(); }));
  return *game.consent.Offer(game.client);
}

// Asks again on a new connection, as the caller does after a cancel, and binds the new offer.
void RetryAndBind(Game& game, const fake::Server& server, const ap::BindOffer& earlier,
                  const std::string& slot = "Player") {
  game.consent.Retry();
  game.Connect(server, slot);
  const auto offer = Offered(game);
  CHECK_NE(offer.proposal_id, earlier.proposal_id);
  CHECK_NE(offer.connection_id, earlier.connection_id);
  REQUIRE(game.consent.Confirm(game.client, offer) == true);
  CHECK(game.consent.Status() == Status::kConfirming);
  REQUIRE(game.RunUntil([&] { return game.consent.Status() == Status::kBound; }));
  CHECK(game.client.Binding().seed == offer.room.seed);
  CHECK_EQ(game.client.Binding().slot, offer.room.slot);
}

const ap::NewGameRoom kRoom{.seed = "11112222333344445555", .slot = 1, .slot_name = "Player"};

}  // namespace

TEST_CASE("new_game_consent_tracks_only_the_loaded_unbound_save") {
  const TempDir dir;
  Game game(dir.path);
  const auto character = archipelago::SaveBinding::Create();

  CHECK_FALSE(game.consent.Track(game.client, ""));
  CHECK_FALSE(game.consent.Track(game.client, character.save_id));  // nothing loaded
  game.client.LoadSave(archipelago::SaveBinding::Create());
  CHECK_FALSE(game.consent.Track(game.client, character.save_id));  // another save loaded
  auto bound = archipelago::SaveBinding::Create();
  bound.seed = kRoom.seed;
  bound.slot = kRoom.slot;
  bound.slot_name = kRoom.slot_name;
  game.client.LoadSave(bound);
  CHECK_FALSE(game.consent.Track(game.client, bound.save_id));
  CHECK(game.consent.Status() == Status::kIdle);

  game.client.LoadSave(character);
  REQUIRE(game.consent.Track(game.client, character.save_id));
  CHECK(game.consent.Status() == Status::kWaiting);
}

TEST_CASE("new_game_consent_offers_nothing_for_an_incompatible_room") {
  auto data = GeneratedSlotData();
  auto features = fake::json::object();
  for (const auto name : data::kFeatures) features[std::string(name)] = false;
  features.erase(features.begin());
  const std::vector<std::pair<const char*, fake::json>> rooms = {
      {"another data version",
       {{"slot_data_version", 1},
        {"data_version", data::kDataVersion + 1},
        {"goal", std::string(data::kGoal)},
        {"features", data["features"]}}},
      {"another goal",
       {{"slot_data_version", 1},
        {"data_version", data::kDataVersion},
        {"goal", "another"},
        {"features", data["features"]}}},
      {"a missing feature",
       {{"slot_data_version", 1},
        {"data_version", data::kDataVersion},
        {"goal", std::string(data::kGoal)},
        {"features", features}}},
      {"no slot data", fake::json::object()},
      {"the delivery rig's seed", data},
  };
  for (const auto& [name, slot_data] : rooms) {
    SUBCASE(name) {
      const TempDir dir;
      Room room(slot_data);
      if (std::string_view(name) == "the delivery rig's seed") {
        room.server.WithRoom([](fake::Room& r) { r.seed = "CodeVeinDelivery"; });
      }
      Game game(dir.path);
      NewCharacter(game);
      game.Connect(room.server);
      REQUIRE(game.RunUntil([&] { return game.Count<ev::Connected>() == 1; }));
      REQUIRE(game.Count<ev::BindProposed>() == 1);
      CHECK(game.consent.Status() == Status::kIncompatible);
      CHECK_FALSE(game.consent.Offer(game.client));
      const auto& proposal = *game.Last<ev::BindProposed>();
      const ap::BindOffer guess{
          .save_id = game.client.Binding().save_id,
          .room = {.seed = proposal.seed, .slot = proposal.slot, .slot_name = proposal.slot_name},
          .unbound_checks = proposal.unbound_checks,
          .proposal_id = proposal.proposal_id,
          .connection_id = game.Last<ev::Connected>()->connection_id,
          .generation = 1};
      CHECK_FALSE(game.consent.Confirm(game.client, guess));
      CHECK(game.Unbound());
    }
  }
}

TEST_CASE("new_game_consent_requires_a_room_the_character_can_store_and_display") {
  const TempDir dir;
  Room room;
  auto identity = kRoom;
  SUBCASE("empty seed") { identity.seed.clear(); }
  SUBCASE("the binding's unbound marker") { identity.seed = "-"; }
  SUBCASE("seed truncated by native text") { identity.seed = std::string("abc\0def", 7); }
  SUBCASE("multiline seed") { identity.seed = "abc\ndef"; }
  SUBCASE("slot zero") { identity.slot = 0; }
  SUBCASE("multiline name") { identity.slot_name = "Player\rOne"; }
  room.server.WithRoom([&](fake::Room& r) {
    r.seed = identity.seed;
    r.slot = identity.slot;
    r.slot_name = identity.slot_name;
    r.players[r.slot] = identity.slot_name;
    r.games[r.slot] = r.game;
  });

  Game game(dir.path);
  NewCharacter(game);
  game.Connect(room.server, identity.slot_name);
  REQUIRE(game.RunUntil([&] { return game.Count<ev::Connected>() == 1; }));
  REQUIRE_EQ(game.Count<ev::BindProposed>(), 1);
  CHECK(game.consent.Status() == Status::kIncompatible);
  CHECK_FALSE(game.consent.Offer(game.client));
  CHECK(game.Unbound());
}

TEST_CASE("new_game_consent_binds_only_the_exact_current_offer") {
  const TempDir dir;
  const Room room;
  Game game(dir.path);
  const auto character = NewCharacter(game);
  game.Connect(room.server);
  const auto offer = Offered(game);
  CHECK(offer.save_id == character.save_id);
  CHECK(offer.room == kRoom);
  CHECK_EQ(offer.proposal_id, game.Last<ev::BindProposed>()->proposal_id);
  CHECK_EQ(offer.connection_id, game.Last<ev::Connected>()->connection_id);

  using Change = void (*)(ap::BindOffer&);
  const std::vector<std::pair<const char*, Change>> changes = {
      {"another proposal", [](ap::BindOffer& o) { ++o.proposal_id; }},
      {"another connection", [](ap::BindOffer& o) { ++o.connection_id; }},
      {"another generation", [](ap::BindOffer& o) { ++o.generation; }},
      {"another save", [](ap::BindOffer& o) { o.save_id = "0000000000000000"; }},
      {"another slot name", [](ap::BindOffer& o) { o.room.slot_name = "Other"; }},
      {"another check count", [](ap::BindOffer& o) { ++o.unbound_checks; }},
  };
  for (const auto& [name, change] : changes) {
    SUBCASE(name) {
      auto shown = offer;
      change(shown);
      CHECK_FALSE(game.consent.Confirm(game.client, shown));
      // A mismatch ends the proposal: the real offer needs a new connection too.
      CHECK(game.consent.Status() == Status::kWaiting);
      CHECK_FALSE(game.consent.Confirm(game.client, offer));
      game.Settle();
      CHECK_FALSE(game.consent.Offer(game.client));
      CHECK(game.Unbound());
      RetryAndBind(game, room.server, offer);
      // Every event stayed the caller's, once.
      CHECK_EQ(game.Count<ev::SaveBound>(), 1);
      CHECK_EQ(game.Count<ev::Connected>(), 2);
      CHECK_EQ(game.Count<ev::BindProposed>(), 2);
    }
  }
}

TEST_CASE("new_game_consent_fails_a_current_answer_that_does_not_commit") {
  const TempDir dir;
  const Room room;
  bool fail_bind = true;
  Game game(dir.path, [&](Operation operation) {
    if (operation == Operation::kBind && std::exchange(fail_bind, false)) {
      throw std::runtime_error("injected binding failure");
    }
  });
  NewCharacter(game);
  game.Connect(room.server);
  const auto offer = Offered(game);

  CHECK_FALSE(game.consent.Confirm(game.client, offer));
  CHECK_FALSE(fail_bind);
  CHECK(game.consent.Status() == Status::kFailed);
  CHECK(game.Unbound());
  game.Settle();
  // No SaveBound, and nothing asks again by itself.
  CHECK_EQ(game.Count<ev::SaveBound>(), 0);
  CHECK(game.consent.Status() == Status::kFailed);
  CHECK_FALSE(game.consent.Offer(game.client));
  CHECK(game.Unbound());

  RetryAndBind(game, room.server, offer);
}

TEST_CASE("new_game_consent_is_not_bound_by_a_binding_it_did_not_confirm") {
  const TempDir dir;
  const Room room;
  auto config = MakeConfig(dir.path);
  config.confirm_bind = false;  // the library binds at once, without a proposal
  Game game(std::move(config));
  NewCharacter(game);
  game.Connect(room.server);
  REQUIRE(game.RunUntil([&] { return game.Count<ev::SaveBound>() == 1; }));
  CHECK_FALSE(game.Unbound());
  CHECK(game.consent.Status() == Status::kFailed);
}

TEST_CASE("new_game_consent_decline_leaves_the_character_unbound_until_retry") {
  const TempDir dir;
  const Room room;
  Game game(dir.path);
  NewCharacter(game);
  ap::BindOffer earlier;

  SUBCASE("a shown offer") {
    game.Connect(room.server);
    earlier = Offered(game);
    REQUIRE(game.consent.Decline(game.client));
    game.Settle();
    CHECK_EQ(game.Count<ev::BindProposed>(), 1);
    CHECK_FALSE(game.consent.Confirm(game.client, earlier));
  }
  SUBCASE("before any proposal") {
    REQUIRE(game.consent.Decline(game.client));
    game.Connect(room.server);
    REQUIRE(game.RunUntil([&] { return game.Count<ev::Connected>() == 1; }));
    game.Settle();
  }
  SUBCASE("between the proposal and its Connected") {
    game.Connect(room.server);
    auto taken = game.Take(Holds<ev::Connected>);
    const auto proposal = std::ranges::find_if(taken, [](const archipelago::Event& event) {
      return std::holds_alternative<ev::BindProposed>(event);
    });
    REQUIRE(proposal != taken.end());
    const auto split = proposal + 1;
    std::vector<archipelago::Event> rest(std::make_move_iterator(split),
                                         std::make_move_iterator(taken.end()));
    taken.erase(split, taken.end());
    game.Hand(std::move(taken));
    REQUIRE(game.consent.Decline(game.client));
    game.Hand(std::move(rest));
    game.Settle();
  }
  CHECK(game.consent.Status() == Status::kDeclined);
  CHECK_FALSE(game.consent.Offer(game.client));
  CHECK(game.Unbound());

  RetryAndBind(game, room.server, earlier);
}

TEST_CASE("new_game_consent_ends_with_its_connection") {
  const TempDir dir;
  Room room;
  bool fail_connect = false;
  Game game(dir.path, [&](Operation operation) {
    if (operation == Operation::kConnect && fail_connect) {
      throw std::runtime_error("injected queue failure");
    }
  });
  const auto character = NewCharacter(game);
  game.Connect(room.server);
  const auto offer = Offered(game);

  SUBCASE("a disconnect") {
    REQUIRE(game.client.RequestDisconnect());
    CHECK_FALSE(game.consent.Offer(game.client));
    REQUIRE(game.RunUntil([&] { return game.Count<ev::Disconnected>() == 1; }));
    CHECK(game.consent.Status() == Status::kWaiting);
  }
  SUBCASE("a new connection to the same room") {
    game.Connect(room.server);
    CHECK_FALSE(game.consent.Offer(game.client));
    const auto replaced = Offered(game);
    CHECK(replaced.room == offer.room);
    CHECK_NE(replaced.connection_id, offer.connection_id);
  }
  SUBCASE("a drop and the library's reconnect") {
    room.server.Drop();
    REQUIRE(game.RunUntil([&] { return game.Count<ev::Connected>() == 2; }));
    const auto replaced = Offered(game);
    CHECK_NE(replaced.connection_id, offer.connection_id);
  }
  SUBCASE("another slot of the same seed") {
    room.server.WithRoom([](fake::Room& r) {
      r.slot = 2;
      r.players = {{1, "Vein"}, {2, "Player"}};
      r.games = {{1, "Test Game"}, {2, "Test Game"}};
    });
    room.server.Drop();
    REQUIRE(game.RunUntil([&] { return game.Count<ev::Connected>() == 2; }));
    const auto replaced = Offered(game);
    CHECK_EQ(replaced.room.slot, 2);
  }
  SUBCASE("the same slot under another name") {
    room.server.WithRoom([](fake::Room& r) { r.slot_name = "Renamed"; });
    room.server.Drop();
    REQUIRE(game.RunUntil([&] { return game.Count<ev::Refused>() > 0; }));
    CHECK(game.consent.Status() == Status::kWaiting);
  }
  SUBCASE("a replacement that could not be queued, which the caller cancels") {
    fail_connect = true;
    CHECK_FALSE(game.client.RequestConnect(room.server.Url(), "Player", "hunter2"));
    // The old connection survives, so only the caller's cancel ends the shown offer.
    CHECK(game.consent.Offer(game.client) == offer);
    REQUIRE(game.consent.Decline(game.client));
    CHECK(game.consent.Status() == Status::kDeclined);
  }
  SUBCASE("the character unloaded, then another loaded") {
    game.client.UnloadSave();
    CHECK_FALSE(game.consent.Offer(game.client));
    game.client.LoadSave(archipelago::SaveBinding::Create());
    REQUIRE(game.RunUntil([&] { return game.Count<ev::BindProposed>() == 2; }));
    CHECK(game.consent.Status() == Status::kWaiting);
    CHECK_FALSE(game.consent.Offer(game.client));
    CHECK_FALSE(game.consent.Confirm(game.client, offer));
    game.client.LoadSave(character);
  }
  SUBCASE("a Track after the offer was shown") {
    REQUIRE(game.consent.Track(game.client, character.save_id));
    const auto again = game.consent.Offer(game.client);
    REQUIRE(again.has_value());
    CHECK_NE(again.value_or(ap::BindOffer{}).generation, offer.generation);
  }
  CHECK_FALSE(game.consent.Confirm(game.client, offer));
  CHECK_FALSE(game.consent.Offer(game.client));
  CHECK(game.Unbound());
}

TEST_CASE("new_game_consent_pairs_a_proposal_only_with_a_live_handshake") {
  const TempDir dir;
  const Room room;
  Game game(dir.path);

  SUBCASE("connected, then the character loaded") {
    game.Connect(room.server);
    REQUIRE(game.RunUntil([&] { return game.Count<ev::Connected>() == 1; }));
    NewCharacter(game);
    const auto offer = Offered(game);
    CHECK_EQ(offer.connection_id, game.Last<ev::Connected>()->connection_id);
    CHECK_EQ(game.Count<ev::Connected>(), 1);
    REQUIRE(game.consent.Confirm(game.client, offer) == true);
    REQUIRE(game.RunUntil([&] { return game.consent.Status() == Status::kBound; }));
  }
  SUBCASE("a proposal seen only after its connection was replaced") {
    game.Connect(room.server);
    REQUIRE(game.RunUntil([&] { return game.Count<ev::Connected>() == 1; }));
    const auto first = game.Last<ev::Connected>()->connection_id;
    const auto character = archipelago::SaveBinding::Create();
    game.client.LoadSave(character);
    auto taken = game.Take(Holds<ev::BindProposed>);
    game.Connect(room.server);
    REQUIRE(game.consent.Track(game.client, character.save_id));
    game.Hand(std::move(taken));
    CHECK(game.consent.Status() == Status::kWaiting);
    CHECK_FALSE(game.consent.Offer(game.client));
    const auto offer = Offered(game);
    CHECK_NE(offer.connection_id, first);
    CHECK_EQ(offer.connection_id, game.Last<ev::Connected>()->connection_id);
  }
  SUBCASE("another client's offer") {
    const TempDir other_dir;
    Game other(other_dir.path);
    NewCharacter(game);
    NewCharacter(other);
    game.Connect(room.server);
    other.Connect(room.server);
    const auto offer = Offered(game);
    const auto other_offer = Offered(other);
    CHECK_NE(offer.connection_id, other_offer.connection_id);
    CHECK_FALSE(other.consent.Confirm(other.client, offer));
    CHECK(other.Unbound());
  }
}

TEST_CASE("new_game_consent_offers_no_proposal_the_library_retired") {
  const TempDir dir;
  const Room room;
  Game game(dir.path);
  game.Connect(room.server);
  REQUIRE(game.RunUntil([&] { return game.Count<ev::Connected>() == 1; }));
  const auto character = archipelago::SaveBinding::Create();
  game.client.LoadSave(character);
  REQUIRE(game.consent.Track(game.client, character.save_id));
  auto tracked = character;  // the save that must end up bound

  // A's proposal, polled on the same live connection and observed late or at once.
  const auto old_batch = game.Take(Holds<ev::BindProposed>);
  const auto old = std::ranges::find_if(old_batch, [](const archipelago::Event& event) {
    return std::holds_alternative<ev::BindProposed>(event);
  });
  REQUIRE(old != old_batch.end());
  const auto old_id = std::get<ev::BindProposed>(*old).proposal_id;

  SUBCASE("observed after another save was loaded and tracked") {
    tracked = archipelago::SaveBinding::Create();
    game.client.LoadSave(tracked);
    REQUIRE(game.consent.Track(game.client, tracked.save_id));
    game.Hand(old_batch);
  }
  SUBCASE("observed after the same binding was loaded again and tracked") {
    game.client.UnloadSave();
    game.client.LoadSave(character);
    REQUIRE(game.consent.Track(game.client, character.save_id));
    game.Hand(old_batch);
  }
  SUBCASE("observed at once, then the same binding loaded again and tracked") {
    game.Hand(old_batch);
    const auto shown = game.consent.Offer(game.client);
    REQUIRE(shown.has_value());
    game.client.LoadSave(character);
    REQUIRE(game.consent.Track(game.client, character.save_id));
    CHECK_FALSE(game.consent.Offer(game.client));
    CHECK_FALSE(game.consent.Confirm(game.client, shown.value_or(ap::BindOffer{})));
  }
  // Before the replacement proposal is polled: no old offer, and the library rejects the old ID.
  CHECK_FALSE(game.consent.Offer(game.client));
  CHECK_FALSE(game.client.AnswerBind(old_id, archipelago::BindDecision::kConfirm));
  CHECK(game.Unbound());

  // The replacement is offered for the tracked save and binds it.
  const auto fresh = Offered(game);
  CHECK_NE(fresh.proposal_id, old_id);
  CHECK(fresh.save_id == tracked.save_id);
  REQUIRE(game.consent.Confirm(game.client, fresh) == true);
  REQUIRE(game.RunUntil([&] { return game.consent.Status() == Status::kBound; }));
  CHECK(game.client.Binding().save_id == tracked.save_id);
}

TEST_CASE("new_game_consent_offers_the_delivery_rig_only_in_its_mode") {
  const TempDir dir;
  Room room;
  // The #19 room (ap/rig.h), its seed and Vein's slot written out: this test's own expectation.
  const ap::NewGameRoom rig{.seed = "CodeVeinDelivery", .slot = 1, .slot_name = "Vein"};
  room.server.WithRoom([&](fake::Room& r) {
    r.seed = rig.seed;
    r.slot = rig.slot;
    r.slot_name = rig.slot_name;
    r.players = {{1, "Vein"}, {2, "Player"}};
    r.games = {{1, "Test Game"}, {2, "Test Game"}};
  });

  SUBCASE("the rig in rig mode: declined, then retried and confirmed") {
    Game game(dir.path, ap::NewGameMode::kDeliveryRig);
    NewCharacter(game);
    game.Connect(room.server, rig.slot_name);
    const auto offer = Offered(game);
    CHECK(offer.room == rig);
    REQUIRE(game.consent.Decline(game.client));
    CHECK(game.consent.Status() == Status::kDeclined);
    game.Settle();
    CHECK_FALSE(game.consent.Offer(game.client));
    CHECK(game.Unbound());
    RetryAndBind(game, room.server, offer, rig.slot_name);
    CHECK(game.client.Binding().slot_name == rig.slot_name);
  }
  SUBCASE("another slot of the rig's seed in rig mode") {
    room.server.WithRoom([](fake::Room& r) {
      r.slot = 2;
      r.slot_name = "Player";
    });
    Game game(dir.path, ap::NewGameMode::kDeliveryRig);
    NewCharacter(game);
    game.Connect(room.server);
    REQUIRE(game.RunUntil([&] { return game.Count<ev::Connected>() == 1; }));
    CHECK(game.consent.Status() == Status::kIncompatible);
    CHECK_FALSE(game.consent.Offer(game.client));
    CHECK(game.Unbound());
  }
  SUBCASE("a generated room in rig mode") {
    room.server.WithRoom([](fake::Room& r) {
      r.seed = kRoom.seed;
      r.slot = kRoom.slot;
      r.slot_name = kRoom.slot_name;
      r.players = {{1, "Player"}, {2, "Other"}};
    });
    Game game(dir.path, ap::NewGameMode::kDeliveryRig);
    NewCharacter(game);
    game.Connect(room.server);
    REQUIRE(game.RunUntil([&] { return game.Count<ev::Connected>() == 1; }));
    CHECK(game.consent.Status() == Status::kIncompatible);
    CHECK_FALSE(game.consent.Offer(game.client));
  }
  SUBCASE("the rig in the default, generated mode") {
    Game game(dir.path);
    NewCharacter(game);
    game.Connect(room.server, rig.slot_name);
    REQUIRE(game.RunUntil([&] { return game.Count<ev::Connected>() == 1; }));
    CHECK(game.consent.Status() == Status::kIncompatible);
    CHECK_FALSE(game.consent.Offer(game.client));
    CHECK(game.Unbound());
  }
}

}  // namespace cvap
