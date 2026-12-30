// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/connection_menu.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <variant>

#include "doctest/doctest.h"
#include "gml/archipelago/items.h"

#include "ap/connection_panel.h"
#include "ap/fake_runtime.h"
#include "ap/save_binding.h"
#include "archipelago/tests/fake_server.h"
#include "cv/connection_panel.h"
#include "cv/events.h"
#include "cv/fake_game_thread.h"
#include "cv/flow.h"
#include "cv/save_record.h"
#include "ue/game_thread.h"

namespace cvap {
namespace {

using aptest::game;
using gml::archipelago::SaveBinding;

TEST_CASE("connection menu shows the disconnected character's full pair despite another config") {
  const aptest::RuntimeFixture fixture;
  fake::Server server;
  const auto endpoint = server.Url();
  server.Stop();
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(std::filesystem::create_directories(saves));
  {
    std::ofstream config(fixture.root / "archipelago.cfg");
    config << "server=" << endpoint << "\nslot=AnotherPlayer\n";
    REQUIRE(config.good());
  }
  REQUIRE(ap::Start(saves));
  REQUIRE(ap::Configured());

  auto binding = SaveBinding::Create();
  binding.seed = "81884490062645558975";
  binding.slot = 7;
  binding.slot_name = "Vein " + std::string(120, 'x') + " % end";
  const auto record = cv::EncodeSaveRecord(2, binding.Encode());
  REQUIRE(record);
  test::OnGameThread([&](ue::GameThread token) {
    aptest::Enter(token, 2, *record);
    aptest::Tick();
    REQUIRE(ap::CharacterReady(token));
    const auto identity = ap::ReadMenuIdentity(token);
    const auto* character = std::get_if<ap::BoundCharacter>(&identity);
    REQUIRE(character != nullptr);
    CHECK(character->seed == binding.seed);
    CHECK(character->slot_name == binding.slot_name);
    CHECK((character->save_id == binding.save_id));
    CHECK(game->table == *record);
    CHECK(game->attempted_write.empty());

    const auto panel = ap::ReadConnectionPanelText(token);
    CHECK(panel.text.contains(u"\nServer at open   "));
    CHECK_FALSE(panel.text.contains(u"AnotherPlayer"));

    SUBCASE("same native slot and room but a different character") {
      binding.save_id = SaveBinding::Create().save_id;
      const auto replacement = cv::EncodeSaveRecord(2, binding.Encode());
      REQUIRE(replacement);
      game->table = *replacement;
    }
    SUBCASE("same ID and room with changed player name") {
      binding.slot_name = "AnotherPlayer";
      const auto replacement = cv::EncodeSaveRecord(2, binding.Encode());
      REQUIRE(replacement);
      game->table = *replacement;
    }
    SUBCASE("same ID with changed room") {
      binding.seed = "changed";
      const auto replacement = cv::EncodeSaveRecord(2, binding.Encode());
      REQUIRE(replacement);
      game->table = *replacement;
    }
    SUBCASE("missing carrier") { game->table.clear(); }
    SUBCASE("invalid payload") {
      const auto invalid = cv::EncodeSaveRecord(2, "invalid");
      REQUIRE(invalid);
      game->table = *invalid;
    }
    SUBCASE("native slot changed") { game->slot = 1; }
    SUBCASE("unknown slot") { game->slot_known = false; }
    SUBCASE("busy") { game->session_busy = true; }
    SUBCASE("Online") { game->offline = false; }
    SUBCASE("title") { game->title = true; }
    SUBCASE("travel") { game->field = false; }
    SUBCASE("unloaded") { cv::Emit(token, {.data = cv::SaveUnloaded{.via = "Title"}}); }
    CHECK(std::holds_alternative<ap::UnverifiedCharacter>(ap::ReadMenuIdentity(token)));
    CHECK(game->attempted_write.empty());
  });
}

TEST_CASE("connection menu distinguishes an attached unbound character from an unverified one") {
  const aptest::RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(std::filesystem::create_directories(saves));
  REQUIRE(ap::Start(saves));
  const auto record = cv::EncodeSaveRecord(2, SaveBinding::Create().Encode());
  REQUIRE(record);
  test::OnGameThread([&](ue::GameThread token) {
    aptest::Enter(token, 2, *record);
    CHECK(std::holds_alternative<ap::UnverifiedCharacter>(ap::ReadMenuIdentity(token)));
    aptest::Tick();
    aptest::Tick();
    REQUIRE(ap::CharacterReady(token));
    CHECK(std::holds_alternative<ap::UnboundCharacter>(ap::ReadMenuIdentity(token)));
    CHECK(game->table == *record);
    CHECK(game->attempted_write.empty());
  });
  ap::Stop();
  test::OnGameThread([](ue::GameThread token) {
    CHECK(std::holds_alternative<ap::UnverifiedCharacter>(ap::ReadMenuIdentity(token)));
  });
}

TEST_CASE("connection menu preserves Unicode without a config") {
  const aptest::RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(std::filesystem::create_directories(saves));
  REQUIRE(ap::Start(saves));
  REQUIRE_FALSE(ap::Configured());

  auto binding = SaveBinding::Create();
  binding.seed = "夜の街";
  binding.slot = 7;
  binding.slot_name = "Étoile 🌙";
  const auto record = cv::EncodeSaveRecord(2, binding.Encode());
  REQUIRE(record);

  test::OnGameThread([&](ue::GameThread token) {
    aptest::Enter(token, 2, *record);
    aptest::Tick();
    const auto identity = ap::ReadMenuIdentity(token);
    const auto* character = std::get_if<ap::BoundCharacter>(&identity);
    REQUIRE(character != nullptr);
    CHECK(character->seed == binding.seed);
    CHECK(character->slot_name == binding.slot_name);
    CHECK((character->save_id == binding.save_id));
    CHECK(game->attempted_write.empty());
  });
}

TEST_CASE("connection menu withholds incomplete saved identities without a config") {
  const aptest::RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(std::filesystem::create_directories(saves));
  REQUIRE(ap::Start(saves));

  auto binding = SaveBinding::Create();
  binding.seed = "81884490062645558975";
  binding.slot = 7;
  binding.slot_name = "Vein";
  SUBCASE("short save ID") { binding.save_id = "x"; }
  SUBCASE("nonhex save ID on an unbound character") {
    binding = SaveBinding::Create();
    binding.save_id = "0123456789abcdeg";
  }
  SUBCASE("missing name") { binding.slot_name.clear(); }
  SUBCASE("partial unbound") { binding.seed.clear(); }
  SUBCASE("invalid player") { binding.slot = 0; }
  SUBCASE("embedded terminator") { binding.slot_name = std::string("Vein\0x", 6); }
  SUBCASE("invalid UTF-8") { binding.slot_name = "Vein\xff"; }
  const auto record = cv::EncodeSaveRecord(2, binding.Encode());
  REQUIRE(record);

  test::OnGameThread([&](ue::GameThread token) {
    aptest::Enter(token, 2, *record);
    aptest::Tick();
    aptest::Tick();
    CHECK(std::holds_alternative<ap::UnverifiedCharacter>(ap::ReadMenuIdentity(token)));
    CHECK(game->table == *record);
    CHECK(game->attempted_write.empty());
  });
}

TEST_CASE("field panel reads the full saved pair on each open and drops stale labels") {
  const aptest::RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(std::filesystem::create_directories(saves));
  REQUIRE(ap::Start(saves));

  auto binding = gml::archipelago::SaveBinding::Create();
  binding.seed = "81884490062645558975";
  binding.slot = 7;
  binding.slot_name = "Étoile 🌙 " + std::string(120, 'x');
  const auto record = cv::EncodeSaveRecord(2, binding.Encode());
  REQUIRE(record);
  const auto fresh = cv::EncodeSaveRecord(2, gml::archipelago::SaveBinding::Create().Encode());
  REQUIRE(fresh);

  test::OnGameThread([&](ue::GameThread token) {
    aptest::Enter(token, 2, *record);
    aptest::Tick();
    const auto shown = ap::ReadConnectionPanelText(token);
    REQUIRE(shown.current);
    CHECK(shown.current(token));
    CHECK(shown.text == u"Archipelago\nSlot name   Étoile 🌙 " + std::u16string(120, u'x') +
                            u"\nSeed   81884490062645558975");
    const auto preview = ap::ReadStatsPreview(token);
    CHECK(preview.tint == cv::PanelTint::kNeutral);
    CHECK(preview.text == u"Archipelago   ·   Unavailable    |    Slot   Étoile 🌙 " +
                              std::u16string(120, u'x') + u"\nSeed   81884490062645558975");
    aptest::game->table = *fresh;
    CHECK_FALSE(preview.current(token));
    CHECK(ap::ReadStatsPreview(token).text.empty());
    CHECK_FALSE(shown.current(token));
    CHECK(ap::ReadConnectionPanelText(token).text == u"Archipelago\nUnverified");
    aptest::Enter(token, 2, *fresh);
    aptest::Tick();
    aptest::Tick();
    CHECK(ap::ReadStatsPreview(token).text.empty());
    const auto unbound = ap::ReadConnectionPanelText(token);
    CHECK(unbound.text == u"Archipelago\nUnbound");
    REQUIRE(unbound.current);
    CHECK(unbound.current(token));
    aptest::game->table = *record;
    CHECK_FALSE(unbound.current(token));
    CHECK(aptest::game->attempted_write.empty());
  });
}

TEST_CASE("held field panel skips carrier scans and expires across a same-slot load") {
  const aptest::RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(std::filesystem::create_directories(saves));
  REQUIRE(ap::Start(saves));
  auto binding = SaveBinding::Create();
  binding.seed = "81884490062645558975";
  binding.slot = 7;
  binding.slot_name = "Vein";
  const auto record = cv::EncodeSaveRecord(2, binding.Encode());
  REQUIRE(record);

  test::OnGameThread([&](ue::GameThread token) {
    aptest::Enter(token, 2, *record);
    const auto waiting = ap::ReadConnectionPanelText(token);
    REQUIRE(waiting.text == u"Archipelago\nUnverified");
    aptest::Tick();
    const auto opened = ap::ReadConnectionPanelText(token);
    REQUIRE(opened.current);
    const auto reads = game->record_reads;
    for (int i = 0; i < 100; ++i) CHECK(opened.held(token));
    CHECK_EQ(game->record_reads, reads);
    const auto reopened = ap::ReadConnectionPanelText(token);
    CHECK_GT(game->record_reads, reads);
    CHECK_EQ(opened.text, reopened.text);
    CHECK_FALSE(waiting.held(token));

    game->session_busy = true;
    CHECK_FALSE(opened.held(token));
    game->session_busy = false;
    game->slot = 1;
    CHECK_FALSE(opened.held(token));
    game->slot = 2;

    binding.save_id = SaveBinding::Create().save_id;
    const auto replacement = cv::EncodeSaveRecord(2, binding.Encode());
    REQUIRE(replacement);
    aptest::Enter(token, 2, *replacement);
    aptest::Tick();
    REQUIRE(ap::CharacterReady(token));
    CHECK_FALSE(opened.held(token));
    CHECK_FALSE(opened.current(token));
    CHECK(game->attempted_write.empty());
  });
}

TEST_CASE("a field menu cannot resume an old view after reloading the identical binding") {
  const aptest::RuntimeFixture fixture;
  const auto saves = fixture.root / "SaveGames";
  REQUIRE(std::filesystem::create_directories(saves));
  REQUIRE(ap::Start(saves));
  auto binding = SaveBinding::Create();
  binding.seed = "夜" + std::string(96, '7') + "%";
  binding.slot = 7;
  binding.slot_name = "Étoile 🌙";
  const auto record = cv::EncodeSaveRecord(2, binding.Encode());
  REQUIRE(record);

  test::OnGameThread([&](ue::GameThread token) {
    aptest::Enter(token, 2, *record);
    aptest::Tick();
    const auto first = ap::ReadConnectionPanelText(token);
    REQUIRE(first.held);
    REQUIRE(first.current);
    REQUIRE(first.held(token));
    const auto expected =
        u"Archipelago\nSlot name   Étoile 🌙\nSeed   夜" + std::u16string(96, u'7') + u"%";
    CHECK(first.text == expected);

    cv::Emit(token, {.data = cv::SaveUnloaded{.via = "Title"}});
    CHECK_FALSE(first.held(token));
    CHECK_FALSE(first.current(token));
    CHECK(ap::ReadConnectionPanelText(token).text == u"Archipelago\nUnverified");

    aptest::Enter(token, 2, *record);
    aptest::Tick();
    REQUIRE(ap::CharacterReady(token));
    CHECK(first.current(token));
    CHECK_FALSE(first.held(token));
    const auto reopened = ap::ReadConnectionPanelText(token);
    REQUIRE(reopened.held);
    CHECK(reopened.held(token));
    CHECK(reopened.text == expected);
    CHECK(game->table == *record);
    CHECK(game->attempted_write.empty());
  });
}

}  // namespace
}  // namespace cvap
