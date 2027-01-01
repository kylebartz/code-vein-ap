// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/new_game.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <random>
#include <ranges>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "doctest/doctest.h"
#include "gml/archipelago/client.h"
#include "gml/archipelago/items.h"
#include "gml/archipelago/session.h"

#include "ap/config.h"
#include "archipelago/tests/client_test_access.h"
#include "archipelago/tests/fake_server.h"
#include "shared-data/shared_data.h"

namespace cvap {
namespace {

namespace archipelago = gml::archipelago;
namespace data = shared_data;
namespace ev = archipelago::event;
namespace fs = std::filesystem;
using ap::NewGameStatus;
using ap::Provenance;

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
// `held` keeps the first Connect unanswered, for a delayed handshake.
struct Room {
  explicit Room(fake::json data = GeneratedSlotData()) : slot_data(std::move(data)) {
    server.SetHook([this](fake::Conn& conn, const fake::json& command) {
      if (command.value("cmd", "") != "Connect") return false;
      const auto room = server.WithRoom([](const fake::Room& r) { return r; });
      if (command.value("name", "") != room.slot_name) return false;  // the default refusal
      if (hold_first && std::exchange(hold_first, false)) {
        held = std::make_unique<fake::Conn>(conn);
        return true;
      }
      conn.Send(ConnectedReply(room, slot_data));
      return true;
    });
  }

  fake::json slot_data;
  // Set before the first Connect; the hook changes them on the server's thread, under its lock.
  mutable bool hold_first = false;
  mutable std::unique_ptr<fake::Conn> held;
  fake::Server server;
};

archipelago::Config MakeConfig(const fs::path& dir) {
  archipelago::Config config;
  config.game = "Test Game";
  config.mod_version = "test-1";
  config.check_log_dir = dir;
  return config;
}

// The title's frame: the validation polls the client alone and sees every event in order.
struct Title {
  explicit Title(const fs::path& dir) : client(MakeConfig(dir)) {}
  Title(const fs::path& dir, std::function<void(archipelago::ClientTestAccess::Operation)> faults)
      : client(archipelago::ClientTestAccess::WithFaults(MakeConfig(dir), std::move(faults))) {}

  // Stand-in for the provenance the upstream Client::IsConnected(connection_id) would give: the
  // test knows which connection is the request's from what the server saw.
  bool RunUntil(const std::function<bool()>& done, Provenance provenance = Provenance::kUnknown,
                std::chrono::milliseconds timeout = std::chrono::seconds(10)) {
    const auto end = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < end) {
      for (auto& event : client.Poll()) {
        validation.Observe(event, provenance);
        events.push_back(std::move(event));
      }
      if (done()) return true;
      // NOLINTNEXTLINE(bugprone-unsafe-functions) -- a game's frame: nothing to block on
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
  }
  // Long enough for a loopback answer that should not come.
  void Settle() {
    RunUntil([] { return false; }, Provenance::kUnknown, std::chrono::milliseconds(300));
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

  archipelago::Client client;
  ap::NewGameValidation validation;
  std::vector<archipelago::Event> events;
};

// The room the consent prompt would show; empty when there is none.
ap::NewGameRoom Shown(const Title& title) {
  return title.validation.Room().value_or(ap::NewGameRoom{});
}

ap::Connection Draft(const fake::Server& server, std::string slot = "Player") {
  return {.server = server.Url(), .slot = std::move(slot), .password = "hunter2"};
}

bool HasCheckLog(const fs::path& dir) {
  return std::ranges::any_of(
      fs::recursive_directory_iterator(dir),
      [](const fs::directory_entry& entry) { return entry.path().extension() == ".checks"; });
}

void Validate(Title& title, const fake::Server& server) {
  REQUIRE(title.validation.Submit(title.client, Draft(server)));
  REQUIRE(title.RunUntil([&] { return title.validation.Status() != NewGameStatus::kValidating; },
                         Provenance::kCurrentRequest));
  REQUIRE(title.validation.Status() == NewGameStatus::kValidated);
}

}  // namespace

TEST_CASE("new_game_refuses_an_invalid_room_before_creation") {
  const TempDir dir;

  SUBCASE("a refused slot") {
    const Room room;
    Title title(dir.path);
    REQUIRE(title.validation.Submit(title.client, Draft(room.server, "Nobody")));
    REQUIRE(title.RunUntil([&] { return title.validation.Status() == NewGameStatus::kRefused; },
                           Provenance::kCurrentRequest));
    CHECK_FALSE(HasCheckLog(dir.path));
    CHECK_FALSE(title.validation.Room());
  }
  SUBCASE("slot data of another version, goal or feature set") {
    const auto fields =
        std::vector<fake::json>{{{"slot_data_version", 1},
                                 {"data_version", 1},
                                 {"goal", "oliver"},
                                 {"features", {{"extra_pickups", false}, {"oliver_seal", false}}}},
                                {{"slot_data_version", 1},
                                 {"data_version", data::kDataVersion},
                                 {"goal", "nobody"},
                                 {"features", {{"extra_pickups", false}, {"oliver_seal", false}}}},
                                {{"slot_data_version", 1},
                                 {"data_version", data::kDataVersion},
                                 {"goal", "oliver"},
                                 {"features", fake::json::object()}},
                                fake::json::object()};
    for (const auto& slot_data : fields) {
      const Room room(slot_data);
      Title title(dir.path);
      REQUIRE(title.validation.Submit(title.client, Draft(room.server)));
      REQUIRE(
          title.RunUntil([&] { return title.validation.Status() == NewGameStatus::kIncompatible; },
                         Provenance::kCurrentRequest));
    }
  }
  SUBCASE("the delivery rig's seed") {
    Room room;
    room.server.WithRoom([](fake::Room& r) { r.seed = "CodeVeinDelivery"; });
    Title title(dir.path);
    REQUIRE(title.validation.Submit(title.client, Draft(room.server)));
    REQUIRE(
        title.RunUntil([&] { return title.validation.Status() == NewGameStatus::kIncompatible; },
                       Provenance::kCurrentRequest));
  }
  SUBCASE("a draft that can't be sent, a rig config or a loaded save") {
    const Room room;
    Title title(dir.path);
    auto draft = Draft(room.server);
    draft.server = "user@host";
    CHECK_FALSE(title.validation.Submit(title.client, draft));
    draft = Draft(room.server);
    draft.delivery_rig = true;
    CHECK_FALSE(title.validation.Submit(title.client, draft));
    title.client.LoadSave(archipelago::SaveBinding::Create());
    CHECK_FALSE(title.validation.Submit(title.client, Draft(room.server)));
    CHECK_EQ(room.server.Count("Connect"), 0U);
  }
}

TEST_CASE("new_game_cancellation_forgets_consent_and_writes_nothing") {
  const TempDir dir;
  const Room room;
  Title title(dir.path);
  Validate(title, room.server);
  REQUIRE(title.validation.Consent(title.client, Shown(title)));

  REQUIRE(title.validation.Cancel(title.client));
  CHECK(title.validation.Status() == NewGameStatus::kIdle);
  CHECK_FALSE(title.validation.BeginCreation(title.client));
  REQUIRE(title.RunUntil(
      [&] { return title.client.State() == archipelago::ConnectionState::kDisconnected; }));
  CHECK(title.client.Binding().save_id.empty());
  CHECK_FALSE(HasCheckLog(dir.path));
}

TEST_CASE("new_game_room_is_only_the_validated_one") {
  const TempDir dir;
  const Room room;
  Title title(dir.path);
  Validate(title, room.server);
  REQUIRE(title.validation.Room());
  CHECK(*title.validation.Room() ==
        ap::NewGameRoom{.seed = "11112222333344445555", .slot = 1, .slot_name = "Player"});
  auto draft = Draft(room.server);
  draft.server = "user@host";
  CHECK_FALSE(title.validation.Submit(title.client, draft));
  CHECK_FALSE(title.validation.Room());
}

// Cancel ends the connection the validation started, and never a loaded save's.
TEST_CASE("new_game_cancel_owns_only_its_own_connection") {
  const TempDir dir;
  const Room room;
  bool fail_connect = false;
  Title title(dir.path, [&](archipelago::ClientTestAccess::Operation operation) {
    if (operation == archipelago::ClientTestAccess::Operation::kConnect && fail_connect) {
      throw std::runtime_error("injected Archipelago fault");
    }
  });
  Validate(title, room.server);
  bool disconnects = true;

  SUBCASE("after a refused resubmission") {
    auto draft = Draft(room.server);
    draft.server = "user@host";
    CHECK_FALSE(title.validation.Submit(title.client, draft));
  }
  SUBCASE("after a replacement that failed to queue") {
    fail_connect = true;
    CHECK(title.validation.Submit(title.client, Draft(room.server)));
  }
  SUBCASE("not with a save loaded") {
    title.client.LoadSave(archipelago::SaveBinding::Create());
    disconnects = false;
  }
  SUBCASE("not after a resubmission found a save loaded") {
    title.client.LoadSave(archipelago::SaveBinding::Create());
    CHECK_FALSE(title.validation.Submit(title.client, Draft(room.server)));
    title.client.UnloadSave();
    disconnects = false;
  }
  REQUIRE(title.validation.Cancel(title.client));
  CHECK(title.validation.Status() == NewGameStatus::kIdle);
  if (disconnects) {
    REQUIRE(title.RunUntil(
        [&] { return title.client.State() == archipelago::ConnectionState::kDisconnected; }));
  }
  title.Settle();
  CHECK_EQ(title.client.State() == archipelago::ConnectionState::kConnected, !disconnects);
  CHECK_EQ(room.server.OpenConnections(), disconnects ? 0 : 1);
}

TEST_CASE("new_game_consent_is_one_creation_on_one_connection") {
  const TempDir dir;
  Room room;
  Title title(dir.path);
  Validate(title, room.server);

  SUBCASE("a room other than the one shown") {
    auto shown = Shown(title);
    shown.slot_name = "Other";
    CHECK_FALSE(title.validation.Consent(title.client, shown));
  }
  SUBCASE("creation once") {
    REQUIRE(title.validation.Consent(title.client, Shown(title)));
    REQUIRE(title.validation.BeginCreation(title.client));
    CHECK_FALSE(title.validation.BeginCreation(title.client));
  }
  SUBCASE("a disconnect between consent and creation") {
    REQUIRE(title.validation.Consent(title.client, Shown(title)));
    room.server.Drop();
    REQUIRE(title.RunUntil([&] { return title.Count<ev::Disconnected>() > 0; }));
    CHECK(title.validation.Status() == NewGameStatus::kInvalidated);
    CHECK_FALSE(title.validation.Room());
    CHECK_FALSE(title.validation.BeginCreation(title.client));
  }
  SUBCASE("a refused resubmission leaves no permission") {
    REQUIRE(title.validation.Consent(title.client, Shown(title)));
    auto draft = Draft(room.server);
    draft.server = "user@host";
    CHECK_FALSE(title.validation.Submit(title.client, draft));
    CHECK(title.validation.Status() == NewGameStatus::kIdle);
    CHECK_FALSE(title.validation.BeginCreation(title.client));
  }
  SUBCASE("a save loaded after consent") {
    REQUIRE(title.validation.Consent(title.client, Shown(title)));
    title.client.LoadSave(archipelago::SaveBinding::Create());
    CHECK_FALSE(title.validation.BeginCreation(title.client));
    CHECK(title.validation.Status() == NewGameStatus::kInvalidated);
  }
  SUBCASE("the same room submitted again needs consent again") {
    REQUIRE(title.validation.Consent(title.client, Shown(title)));
    Validate(title, room.server);
    CHECK_FALSE(title.validation.BeginCreation(title.client));
  }
}

TEST_CASE("new_game_binds_the_adopted_character_to_the_consented_room") {
  const TempDir dir;
  const Room room;
  Title title(dir.path);
  Validate(title, room.server);
  REQUIRE(title.validation.Consent(title.client, Shown(title)));
  REQUIRE(title.validation.BeginCreation(title.client));

  // The runtime's first durable identity: the character's binding, created unbound.
  const auto binding = archipelago::SaveBinding::Create();
  REQUIRE(title.validation.AdoptCharacter(binding.save_id));
  title.client.LoadSave(binding);
  REQUIRE(title.RunUntil([&] { return title.Count<ev::BindProposed>() == 1; }));
  const auto answered = title.validation.Answer(title.client, *title.Last<ev::BindProposed>());
  REQUIRE(answered);
  CHECK(*answered);

  REQUIRE(title.RunUntil([&] { return title.Count<ev::SaveBound>() == 1; }));
  const auto& bound = title.Last<ev::SaveBound>()->binding;
  CHECK_EQ(bound.save_id, binding.save_id);
  CHECK_EQ(bound.seed, "11112222333344445555");
  CHECK_EQ(bound.slot, 1);
  CHECK_EQ(bound.slot_name, "Player");
  CHECK(title.client.Binding().Bound());
  CHECK(title.validation.Status() == NewGameStatus::kBound);
}

TEST_CASE("new_game_refuses_a_changed_room_or_another_character") {
  const TempDir dir;
  Room room;
  Title title(dir.path);
  Validate(title, room.server);
  REQUIRE(title.validation.Consent(title.client, Shown(title)));
  REQUIRE(title.validation.BeginCreation(title.client));
  const auto binding = archipelago::SaveBinding::Create();
  REQUIRE(title.validation.AdoptCharacter(binding.save_id));

  SUBCASE("the same seed with another slot and name") {
    room.server.WithRoom([](fake::Room& r) {
      r.slot = 2;
      r.slot_name = "Player";
      r.players = {{1, "Vein"}, {2, "Player"}};
      r.games = {{1, "Test Game"}, {2, "Test Game"}};
    });
    room.server.Drop();
    REQUIRE(title.RunUntil([&] { return title.Count<ev::Connected>() == 2; }));
    CHECK(title.validation.Status() == NewGameStatus::kInvalidated);
    title.client.LoadSave(binding);
    REQUIRE(title.RunUntil([&] { return title.Count<ev::BindProposed>() == 1; }));
    const auto& proposal = *title.Last<ev::BindProposed>();
    CHECK_EQ(proposal.slot, 2);
    CHECK_FALSE(title.validation.Answer(title.client, proposal));
  }
  SUBCASE("the same seed and slot under another name") {
    room.server.WithRoom([](fake::Room& r) { r.slot_name = "Renamed"; });
    room.server.Drop();
    REQUIRE(title.RunUntil([&] { return title.Count<ev::Refused>() > 0; }));
    CHECK(title.validation.Status() == NewGameStatus::kInvalidated);
  }
  SUBCASE("another character, then the adopted one again") {
    title.client.LoadSave(archipelago::SaveBinding::Create());
    REQUIRE(title.RunUntil([&] { return title.Count<ev::BindProposed>() == 1; }));
    CHECK_FALSE(title.validation.Answer(title.client, *title.Last<ev::BindProposed>()));
    title.client.LoadSave(binding);
    REQUIRE(title.RunUntil([&] { return title.Count<ev::BindProposed>() == 2; }));
    CHECK_FALSE(title.validation.Answer(title.client, *title.Last<ev::BindProposed>()));
  }
  title.Settle();
  CHECK_EQ(title.Count<ev::SaveBound>(), 0U);
  CHECK_FALSE(title.client.Binding().Bound());
}

// The pinned client's limits (research/connection-ui.md, "Archipelago boundary"): a Connected
// alone doesn't say which request it answers, so nothing is authorized from it.
TEST_CASE("new_game_authorizes_nothing_from_a_connection_of_unknown_provenance") {
  const TempDir dir;
  Room room;

  SUBCASE("a pinned client's Connected") {
    Title title(dir.path);
    REQUIRE(title.validation.Submit(title.client, Draft(room.server)));
    REQUIRE(title.RunUntil([&] { return title.Count<ev::Connected>() == 1; }));
    CHECK(title.validation.Status() == NewGameStatus::kUnverified);
    CHECK_FALSE(title.validation.Consent(title.client, Shown(title)));
    CHECK_FALSE(title.validation.BeginCreation(title.client));
  }
  SUBCASE("a replacement that failed to queue keeps the old connection") {
    bool fail_connect = false;
    Title title(dir.path, [&](archipelago::ClientTestAccess::Operation operation) {
      if (operation == archipelago::ClientTestAccess::Operation::kConnect && fail_connect) {
        throw std::runtime_error("injected Archipelago fault");
      }
    });
    Validate(title, room.server);
    REQUIRE(title.validation.Consent(title.client, Shown(title)));
    fail_connect = true;
    REQUIRE(title.validation.Submit(title.client, Draft(room.server)));  // Connect() is void
    CHECK(title.validation.Status() == NewGameStatus::kValidating);
    // The old request's connection reconnects by itself and answers with the same room.
    room.server.Drop();
    REQUIRE(title.RunUntil([&] { return title.Count<ev::Connected>() == 2; }));
    CHECK_EQ(room.server.Count("Connect"), 2U);
    CHECK(title.Count<ev::Log>() > 0);  // the only sign the replacement failed
    CHECK(title.client.State() == archipelago::ConnectionState::kConnected);
    CHECK(title.validation.Status() == NewGameStatus::kUnverified);
    CHECK_FALSE(title.validation.Consent(title.client, Shown(title)));
    CHECK_FALSE(title.validation.BeginCreation(title.client));
  }
  SUBCASE("a delayed handshake of the old request for the same slot") {
    room.hold_first = true;
    Title title(dir.path);
    REQUIRE(title.validation.Submit(title.client, Draft(room.server)));
    REQUIRE(fake::WaitUntil([&] { return room.server.Count("Connect") == 1; }));
    REQUIRE(title.validation.Submit(title.client, Draft(room.server)));
    REQUIRE(title.RunUntil([&] { return title.Count<ev::Connected>() == 1; }));
    // The old socket's late answer reaches no one; only the new request's handshake came.
    room.held->Send(ConnectedReply(room.server.WithRoom([](const fake::Room& r) { return r; }),
                                   room.slot_data));
    title.Settle();
    CHECK_EQ(title.Count<ev::Connected>(), 1U);
    CHECK_EQ(room.server.Connections(), 2);
    // Its event looks the same as the old request's would: nothing in the pinned API tells.
    CHECK(title.validation.Status() == NewGameStatus::kUnverified);
  }
}

}  // namespace cvap
