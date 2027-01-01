// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/bind_prompt.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>

#include "doctest/doctest.h"
#include "gml/archipelago/items.h"

#include "ap/fake_runtime.h"
#include "ap/save_binding.h"
#include "archipelago/tests/fake_server.h"
#include "cv/fake_game_thread.h"
#include "cv/save_record.h"
#include "support/fake_host.h"
#include "ue/game_thread.h"

namespace cvap {
namespace {

using aptest::game;
using aptest::Tick;

void StartRig(const aptest::RuntimeFixture& fixture, fake::Server& server) {
  // #19's delivery fixture (tools/README.md). Only the submitted slot can connect.
  server.WithRoom([](fake::Room& room) {
    room.seed = "CodeVeinDelivery";
    room.game = "Code Vein";
    room.slot_name = "Vein";
    room.players = {{1, "Vein"}};
    room.games = {{1, "Code Vein"}};
    room.locations[591001] = {.item = 100, .receiver = 1};
  });
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(std::filesystem::create_directories(saves));
  {
    std::ofstream config(fixture.root / "archipelago.cfg");
    config << "server=" << server.Url() << "\nslot=Other\nchecks=delivery-rig\n";
    REQUIRE(config.good());
  }
  test::Logged().clear();
  REQUIRE(ap::Start(saves));
}

ap::BindOwner Load(ue::GameThread thread, const cv::SaveRecord& record) {
  aptest::Enter(thread, 1, record);
  for (int tick = 0; tick < 5; ++tick) Tick();
  const auto owner = ap::CurrentBindOwner(thread);
  if (!owner) {
    FAIL("the unbound character has no binding form");
    return {};
  }
  return *owner;
}

ap::BindPromptView Await(ue::GameThread thread, ap::BindPrompt& prompt,
                         const ap::BindRequest& request) {
  ap::BindPromptView view;
  REQUIRE(fake::WaitUntil([&] {
    Tick();
    const auto next = prompt.Refresh(thread, request);
    REQUIRE(next.has_value());
    view = *next;
    return view.offer.has_value();
  }));
  return view;
}

}  // namespace

TEST_CASE("only the displayed binding prompt can confirm the draft room once") {
  const aptest::RuntimeFixture fixture;
  fake::Server server;
  StartRig(fixture, server);
  const auto save = gml::archipelago::SaveBinding::Create();
  const auto record = cv::EncodeSaveRecord(1, save.Encode());
  REQUIRE(record);
  test::OnGameThread([&](ue::GameThread thread) {
    const auto owner = Load(thread, *record);
    ap::BindPrompt prompt;
    const auto waiting = prompt.Submit(thread, owner, server.Url(), "Vein", "dummy-password");
    REQUIRE(waiting);
    CHECK_FALSE(waiting->offer.has_value());
    CHECK_FALSE(prompt.Confirm(thread, *waiting));
    const auto shown = Await(thread, prompt, waiting->request);
    REQUIRE(shown.offer.has_value());
    CHECK_EQ(shown.offer->room.seed, "CodeVeinDelivery");
    CHECK_EQ(shown.offer->room.slot_name, "Vein");
    CHECK_EQ(shown.offer->unbound_checks, 0);
    CHECK_EQ(shown.offer->save_id, save.save_id);
    CHECK_FALSE(prompt.Back(thread, *waiting));
    CHECK(game->table == *record);
    const auto commands = server.Commands("Connect");
    REQUIRE_EQ(commands.size(), 1);
    CHECK_EQ(commands.front().at("password"), "dummy-password");
    REQUIRE(prompt.Confirm(thread, shown));
    CHECK_FALSE(prompt.Confirm(thread, shown));
    CHECK_FALSE(prompt.Back(thread, shown));
    CHECK_FALSE(prompt.Refresh(thread, waiting->request));
    const auto payload = cv::DecodeSaveRecord(1, game->table);
    REQUIRE(payload);
    REQUIRE(payload->has_value());
    const auto binding = gml::archipelago::SaveBinding::Decode(payload->value());
    REQUIRE(binding.has_value());
    CHECK_EQ(binding->save_id, save.save_id);
    CHECK_EQ(binding->seed, "CodeVeinDelivery");
    CHECK_EQ(binding->slot_name, "Vein");
    CHECK_FALSE(payload->value().contains("dummy-password"));
  });
  CHECK(std::ranges::none_of(test::Logged(),
                             [](const auto& line) { return line.contains("dummy-password"); }));
}

TEST_CASE("Back while waiting or offered allows a new binding prompt without a reload") {
  const aptest::RuntimeFixture fixture;
  fake::Server server;
  StartRig(fixture, server);
  const auto record = cv::EncodeSaveRecord(1, gml::archipelago::SaveBinding::Create().Encode());
  REQUIRE(record);
  test::OnGameThread([&](ue::GameThread thread) {
    const auto owner = Load(thread, *record);
    ap::BindPrompt prompt;
    const auto first = prompt.Submit(thread, owner, server.Url(), "Vein", {});
    REQUIRE(first);
    auto shown = *first;
    SUBCASE("still waiting") {}
    SUBCASE("the offer arrived before Back but the waiting view had not refreshed") {
      REQUIRE(fake::WaitUntil([&] {
        Tick();
        return ap::PendingBindOffer(thread, first->request).has_value();
      }));
      CHECK_FALSE(prompt.Back(thread, shown));
      const auto refreshed = prompt.Refresh(thread, first->request);
      REQUIRE(refreshed);
      REQUIRE(refreshed->offer.has_value());
      shown = *refreshed;
    }
    SUBCASE("declining an offer") { shown = Await(thread, prompt, first->request); }
    REQUIRE(prompt.Back(thread, shown));
    CHECK_FALSE(prompt.Refresh(thread, first->request));
    CHECK(game->table == *record);

    const auto retry = prompt.Submit(thread, owner, server.Url(), "Vein", {});
    REQUIRE(retry);
    const auto current = Await(thread, prompt, retry->request);
    CHECK_FALSE(prompt.Refresh(thread, first->request));
    CHECK_FALSE(prompt.Back(thread, shown));
    CHECK_FALSE(prompt.Confirm(thread, shown));
    CHECK(game->table == *record);
    REQUIRE(prompt.Confirm(thread, current));
  });
}

TEST_CASE("a stale binding form cannot submit or display a replacement's offer") {
  const aptest::RuntimeFixture fixture;
  fake::Server server;
  StartRig(fixture, server);
  const auto record = cv::EncodeSaveRecord(1, gml::archipelago::SaveBinding::Create().Encode());
  REQUIRE(record);
  test::OnGameThread([&](ue::GameThread thread) {
    const auto previous = Load(thread, *record);
    const auto owner = Load(thread, *record);
    CHECK_NE(owner.generation, previous.generation);
    ap::BindPrompt old;
    CHECK_FALSE(old.Submit(thread, previous, server.Url(), "Vein", {}));
    const auto first = old.Submit(thread, owner, server.Url(), "Vein", {});
    REQUIRE(first);
    const auto shown = Await(thread, old, first->request);

    ap::BindPrompt replacement;
    const auto next = replacement.Submit(thread, owner, server.Url(), "Vein", {});
    REQUIRE(next);
    const auto current = Await(thread, replacement, next->request);
    const auto stale = old.Refresh(thread, first->request);
    if (stale) CHECK_FALSE(stale->offer.has_value());
    CHECK_FALSE(old.Confirm(thread, shown));
    CHECK_FALSE(old.Back(thread, shown));
    CHECK_FALSE(replacement.Submit(thread, previous, server.Url(), "Vein", {}));
    CHECK(game->table == *record);
    REQUIRE(replacement.Confirm(thread, current));
  });
}

}  // namespace cvap
