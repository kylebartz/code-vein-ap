// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/bind_prompt.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

#include "doctest/doctest.h"
#include "gml/archipelago/items.h"

#include "ap/connection_panel.h"
#include "ap/fake_runtime.h"
#include "ap/save_binding.h"
#include "archipelago/tests/fake_server.h"
#include "base/error.h"
#include "cv/button_events.h"
#include "cv/connection_panel.h"
#include "cv/fake_game_thread.h"
#include "cv/pointer_receiver.h"
#include "cv/save_record.h"
#include "support/fake_host.h"
#include "ue/game_thread.h"

namespace cvap {
namespace {

using aptest::game;
using aptest::Tick;

void StartRig(const aptest::RuntimeFixture& fixture, fake::Server& server,
              std::string_view slot = "Other") {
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
    config << "server=" << server.Url() << "\nslot=" << slot
           << "\npassword=config-secret\nchecks=delivery-rig\n";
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

#ifdef CVAP_DEV
TEST_CASE("Stats asks for consent on the verified unbound character") {
  const aptest::RuntimeFixture fixture;
  fake::Server server;
  StartRig(fixture, server, "Vein");
  const auto save = gml::archipelago::SaveBinding::Create();
  const auto record = cv::EncodeSaveRecord(1, save.Encode());
  REQUIRE(record);
  test::OnGameThread([&](ue::GameThread thread) {
    using enum cv::SettingsAction;
    using enum cv::ActionEvent;
    const auto attachment = Load(thread, *record);
    const auto caption = ap::ReadStatsPreview(thread);
    REQUIRE(caption.actions);
    CHECK_EQ(caption.text, u"Archipelago\nUnbound");
    cv::PointerOwner owner{.generation = 1, .selection = 1, .focus = 1};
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
      const auto result = send(kClicked, action);
      REQUIRE(result);
      return *result;
    };
    const auto wait = [&] {
      REQUIRE(fake::WaitUntil([&] {
        Tick();
        const auto refreshed = send(kRefresh);
        REQUIRE(refreshed);
        if (!refreshed->confirm_bind) return false;
        CHECK_EQ(refreshed->message, u"Bind this character? Reopen Stats to verify.");
        CHECK_EQ(refreshed->offer, u"Seed   CodeVeinDelivery\nSlot   Vein\nChecks to merge   0");
        return true;
      }));
    };

    const auto opened = send(kShow);
    REQUIRE(opened);
    CHECK(opened->connect);
    CHECK_FALSE(opened->message.contains(u"config-secret"));
    CHECK_EQ(server.Connections(), 0);
    const auto unsolicited = send(kClicked);
    REQUIRE(unsolicited);
    CHECK_FALSE(unsolicited->cancel_bind);
    CHECK_EQ(server.Connections(), 0);
    const auto waiting = click(kConnect);
    CHECK(waiting.cancel_bind);
    CHECK_FALSE(waiting.confirm_bind);
    CHECK_FALSE(waiting.message.contains(u"config-secret"));
    SUBCASE("No while waiting") {
      CHECK(click(kNo).connect);
      CHECK_EQ(*record, game->table);
    }
    SUBCASE("Back after an unseen proposal") {
      REQUIRE(fake::WaitUntil([&] {
        Tick();
        return ap::PendingBindOffer(thread).has_value();
      }));
      REQUIRE(send(kHide));
      CHECK_FALSE(ap::PendingBindOffer(thread));
      CHECK_EQ(*record, game->table);
    }
    SUBCASE("offered") {
      wait();
      const auto commands = server.Commands("Connect");
      REQUIRE_EQ(commands.size(), 1);
      CHECK_EQ(commands.front().at("password"), "config-secret");
      CHECK_EQ(*record, game->table);
      const int reads = game->record_reads;
      REQUIRE(send(kRefresh));
      CHECK_EQ(game->record_reads, reads);
      SUBCASE("No can retry and bind on Yes only") {
        CHECK(click(kNo).connect);
        CHECK_EQ(*record, game->table);
        CHECK_FALSE(ap::PendingBindOffer(thread));
        REQUIRE(click(kConnect).cancel_bind);
        wait();
        REQUIRE(send(kPressed, kYes));
        CHECK_EQ(game->table, *record);
        REQUIRE(send(kReleased, kYes));
        CHECK_EQ(game->table, *record);
        REQUIRE(send(kClicked, kYes));
        CHECK_FALSE(send(kClicked, kYes));
        CHECK_FALSE(caption.held(thread));
        const auto payload = cv::DecodeSaveRecord(1, game->table);
        REQUIRE(payload);
        REQUIRE(payload->has_value());
        const auto binding = gml::archipelago::SaveBinding::Decode(payload->value());
        REQUIRE(binding.has_value());
        CHECK_EQ(binding->save_id, save.save_id);
        CHECK_EQ(binding->seed, "CodeVeinDelivery");
        CHECK_EQ(binding->slot_name, "Vein");
        CHECK_FALSE(payload->value().contains("config-secret"));
      }
      SUBCASE("Back dismisses a displayed proposal") {
        REQUIRE(send(kHide));
        CHECK_FALSE(ap::PendingBindOffer(thread));
        CHECK_EQ(*record, game->table);
      }
      SUBCASE("waiting No cannot decline an offer arriving during the press") {
        REQUIRE(click(kNo).connect);
        REQUIRE(click(kConnect).cancel_bind);
        REQUIRE(send(kPressed, kNo));
        wait();
        REQUIRE(send(kReleased, kNo));
        REQUIRE(send(kClicked, kNo));
        CHECK(ap::PendingBindOffer(thread));
        CHECK_EQ(*record, game->table);
      }
      const auto disconnects = [] {
        return std::ranges::count_if(test::Logged(), [](const auto& line) {
          return line.contains("Archipelago: disconnect requested");
        });
      };
      SUBCASE("a failed invalidation disconnects before binding") {
        game->fail_invalidation = true;
        const int before = game->invalidations;
        const auto result = click(kYes);
        CHECK_EQ(game->invalidations, before + 1);
        CHECK_EQ(*record, game->table);
        CHECK_FALSE(result.connect);
        CHECK_FALSE(result.confirm_bind);
        CHECK_EQ(result.message, u"Check character binding");
        CHECK_FALSE(ap::CurrentBindOwner(thread));
        CHECK_FALSE(ap::PendingBindOffer(thread));
        CHECK(fake::WaitUntil([&] { return server.OpenConnections() == 0; }));
        REQUIRE(send(kHide));
        CHECK_EQ(server.Connections(), 1);
        CHECK_EQ(disconnects(), 1);
      }
      SUBCASE("a failure after commit never invites a second binding") {
        SUBCASE("write") { game->fail_write = true; }
        SUBCASE("readback") { game->fail_readback = true; }
        const auto result = click(kYes);
        CHECK_FALSE(result.connect);
        CHECK_FALSE(result.confirm_bind);
        CHECK_EQ(result.message, u"Check character binding");
        CHECK_FALSE(ap::CurrentBindOwner(thread));
        REQUIRE(send(kHide));
        CHECK(fake::WaitUntil([&] { return server.OpenConnections() == 0; }));
        CHECK_EQ(disconnects(), 1);
      }
      SUBCASE("a stale Yes release and click leave the waiting dialog usable") {
        auto view = send(kPressed, kYes);
        REQUIRE(view);
        REQUIRE(view->confirm_bind);
        server.Stop();
        REQUIRE(fake::WaitUntil([&] {
          Tick();
          return !ap::PendingBindOffer(thread);
        }));
        SUBCASE("release refreshes the offer") {}
        SUBCASE("idle refresh already hid Yes") {
          view = send(kRefresh);
          REQUIRE(view);
          REQUIRE(view->cancel_bind);
        }
        const cv::ButtonBatch batch{.owner = 1,
                                    .id = 1,
                                    .events = {{{.control = 4, .edge = cv::ButtonEdge::kReleased},
                                                {.control = 4, .edge = cv::ButtonEdge::kClicked}}},
                                    .count = 2};
        const auto delivered = view->Dispatch(
            batch, [&](cv::SettingsAction target, cv::ButtonEvent edge) -> Result<void> {
              CHECK_EQ(target, kYes);
              CHECK_EQ(edge.edge, cv::ButtonEdge::kReleased);
              const auto next = send(kReleased, target);
              REQUIRE(next);
              *view = *next;
              return {};
            });
        REQUIRE(delivered);
        CHECK(view->cancel_bind);
        CHECK_EQ(game->table, *record);
        server.Start();
        wait();
        REQUIRE(send(kClicked, kYes));
        CHECK_EQ(game->table, *record);
        CHECK_EQ(click(kYes).message, u"Character bound");
      }
      SUBCASE("a replacement handshake with identical text still needs a fresh Yes") {
        const auto original = ap::PendingBindOffer(thread);
        REQUIRE(original.has_value());
        REQUIRE(send(kPressed, kYes));
        server.Drop();
        REQUIRE(fake::WaitUntil([&] {
          Tick();
          const auto next = ap::PendingBindOffer(thread);
          return next && next->proposal_id != original->proposal_id;
        }));
        SUBCASE("the next inspection refreshes before release") { REQUIRE(send(kRefresh)); }
        SUBCASE("the release comes first") {}
        REQUIRE(send(kReleased, kYes));
        REQUIRE(send(kClicked, kYes));
        CHECK_EQ(*record, game->table);
        REQUIRE(ap::PendingBindOffer(thread).has_value());
        CHECK_EQ(click(kYes).message, u"Character bound");
      }
      SUBCASE("old Yes and Back cannot touch a later request") {
        REQUIRE(send(kPressed, kYes));
        SUBCASE("same attachment") {}
        SUBCASE("reloaded attachment") { CHECK_NE(Load(thread, *record), attachment); }
        const auto current = ap::CurrentBindOwner(thread);
        REQUIRE(current.has_value());
        ap::BindPrompt newer;
        const auto next = newer.Submit(thread, *current, server.Url(), "Vein", {});
        REQUIRE(next);
        const auto other = Await(thread, newer, next->request);
        const auto released = send(kReleased, kYes);
        const auto clicked = send(kClicked, kYes);
        CHECK_FALSE((released && clicked && clicked->message == u"Character bound"));
        REQUIRE(send(kHide));
        CHECK_EQ(*record, game->table);
        CHECK(ap::PendingBindOffer(thread) == other.offer);
      }
    }
  });
  CHECK(std::ranges::none_of(test::Logged(),
                             [](const auto& line) { return line.contains("config-secret"); }));
}
#endif
}  // namespace cvap
