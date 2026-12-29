// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "dev/journal.h"

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "doctest/doctest.h"

#include "cv/events.h"
#include "cv/flag_copy.h"
#include "cv/flow.h"
#include "support/fake_host.h"
#include "ue/game_thread.h"
#include "ue/task_queue.h"

namespace cvap {

namespace {

cv::Event Death(std::string character, std::string level) {
  return {.tick = 48211,
          .data = cv::PlayerDied{.character = std::move(character), .level = std::move(level)}};
}

TEST_CASE("a PlayerDied line: the prefix, the name, the tick, then its fields") {
  CHECK_EQ(dev::JournalLine(Death("BP_Player_C_0", "MainGame")),
           "journal PlayerDied tick=48211 character=BP_Player_C_0 level=MainGame");
}

TEST_CASE("a ShopPurchase line keeps the trader and product keys and whole price") {
  // Shang's first exchange row in DT_TradeItem_FieldTrader1 (research/shops.md).
  const cv::Event event{.tick = 7234,
                        .data = cv::ShopPurchase{.vendor = "FieldTrader1",
                                                 .slot = "FieldTrader1-1-1",
                                                 .article = "DA_Item_Expendables_Support_1",
                                                 .count = 2,
                                                 .limited = true,
                                                 .trade_points = 6,
                                                 .materials = {}}};
  CHECK_EQ(dev::JournalLine(event),
           "journal ShopPurchase tick=7234 vendor=FieldTrader1 slot=FieldTrader1-1-1 "
           "article=DA_Item_Expendables_Support_1 count=2 limited=1 haze=0 trade_points=6 "
           "materials_count=0");
}

TEST_CASE("a BossRewards line keeps the arena keys and all four reward lists") {
  // The Underground arena's authored lists (research/bosses.md).
  const cv::Event rewards{
      .tick = 9120,
      .data = cv::BossRewards{
          .actor = "BP_BossArea_St02",
          .level = "St02_Underpass_Enemy",
          .package = "/Game/Environment/St02_Underpass/Maps/St02_Underpass_Enemy",
          .area_id = "None",
          .defeat_symbol = "Boss_St02",
          .append_defeat_symbol = {},
          .phase = 1,
          .host = {{.article = "DA_WeaponArticle_Hammer_A_Col2", .count = 1, .once_symbol = {}}},
          .guest = {},
          .co_op_host = {{.article = "DA_Item_Other_EnhanceOath_2", .count = 1}},
          .co_op_guest = {{.article = "DA_Item_Other_EnhanceOath_2", .count = 1}}}};
  CHECK_EQ(dev::JournalLine(rewards),
           "journal BossRewards tick=9120 actor=BP_BossArea_St02 level=St02_Underpass_Enemy "
           "package=/Game/Environment/St02_Underpass/Maps/St02_Underpass_Enemy area_id=None "
           "defeat_symbol=Boss_St02 append_defeat_symbol=\"\" phase=1 not_goal=0 last_boss=0 "
           "award_withheld=0 "
           "host_count=1 host_0_article=DA_WeaponArticle_Hammer_A_Col2 host_0_count=1 "
           "host_0_gain_only_once=0 host_0_once_symbol=\"\" guest_count=0 "
           "co_op_host_count=1 co_op_host_0_article=DA_Item_Other_EnhanceOath_2 "
           "co_op_host_0_count=1 co_op_guest_count=1 "
           "co_op_guest_0_article=DA_Item_Other_EnhanceOath_2 co_op_guest_0_count=1");
}

TEST_CASE("an ItemGained line: the article, the count and the owner") {
  // As the pickup of FieldTrigger_Item_C11_12 gave it (research/engine.md, "Hooking a member
  // function").
  const cv::Event gained{
      .tick = 9120,
      .data = cv::ItemGained{
          .article = "DA_Item_Expendables_NonEssential_9", .count = 1, .owner = "BP_Player_C_0"}};
  CHECK_EQ(dev::JournalLine(gained),
           "journal ItemGained tick=9120 article=DA_Item_Expendables_NonEssential_9 count=1 "
           "owner=BP_Player_C_0");
}

TEST_CASE("a restoration line keeps the reward path, memory candidates, and same-tick flags") {
  const cv::Event restored{
      .tick = 16503,
      .data = cv::VestigeRestored{
          .article = "DA_Item_BloodCrystal_CrystalNormal_243",
          .article_path =
              "/Game/Items/Category/BloodCrystal/DA_Item_BloodCrystal_CrystalNormal_243."
              "DA_Item_BloodCrystal_CrystalNormal_243",
          .count = 1,
          .article_flag = "IAF_BloodCrystal_CrystalNormal_243",
          .memory = "Memory_e02430.Museum.PlayerStart",
          .memory_row = "Memory_e02430",
          .symbol = "e02430",
          .flags = {{.name = "IAF_BloodCrystal_CrystalNormal_243",
                     .map = cv::FlagMap::kBool,
                     .old = 0,
                     .now = 1,
                     .setter = cv::Setter::kSetGameProgress}}}};
  CHECK_EQ(
      dev::JournalLine(restored),
      "journal VestigeRestored tick=16503 article=DA_Item_BloodCrystal_CrystalNormal_243 "
      "article_path=/Game/Items/Category/BloodCrystal/DA_Item_BloodCrystal_CrystalNormal_243."
      "DA_Item_BloodCrystal_CrystalNormal_243 count=1 "
      "article_flag=IAF_BloodCrystal_CrystalNormal_243 memory=Memory_e02430.Museum.PlayerStart "
      "memory_row=Memory_e02430 symbol=e02430 flags=IAF_BloodCrystal_CrystalNormal_243");
}

TEST_CASE("a chest line keeps the opening tick and all configured contents") {
  const cv::Event opened{
      .tick = 169,
      .data = cv::ChestOpened{
          .actor = "BP_ItemBox4_2171",
          .level = "St02_Underpass_GameBP",
          .package = "/Game/Environment/St02_Underpass/Maps/St02_Underpass_GameBP",
          .hold_name = "State",
          .hold_value = true,
          .contents = {{.article = "DA_JinkakuArticle_Drape2", .count = 1, .grind = 0}},
          .flags = {}}};
  CHECK_EQ(
      dev::JournalLine(opened),
      "journal ChestOpened tick=169 actor=BP_ItemBox4_2171 level=St02_Underpass_GameBP "
      "package=/Game/Environment/St02_Underpass/Maps/St02_Underpass_GameBP hold_name=State "
      "hold_value=1 contents=1 article_0=DA_JinkakuArticle_Drape2 count_0=1 grind_0=0 flags=\"\" "
      "withheld=0");
}

TEST_CASE("a value that is empty or holds a separator or a control character is quoted") {
  CHECK_EQ(dev::JournalLine(Death("", "a b")),
           R"(journal PlayerDied tick=48211 character="" level="a b")");
  CHECK_EQ(dev::JournalLine(Death("k=v", R"(say "hi" \ there)")),
           R"(journal PlayerDied tick=48211 character="k=v" level="say \"hi\" \\ there")");
  CHECK_EQ(dev::JournalLine(Death("line\nnext\ttab\rret", std::string("nul\0bell\x7F", 9))),
           R"(journal PlayerDied tick=48211 character="line\nnext\ttab\rret" )"
           R"(level="nul\x00bell\x7F")");
  // Anything else stays as it is, UTF-8 included.
  CHECK_EQ(dev::JournalLine(Death("BP_Player_C_0", "Säule_St02:Persistent.Level")),
           "journal PlayerDied tick=48211 character=BP_Player_C_0 "
           "level=Säule_St02:Persistent.Level");
}

TEST_CASE("the flag journal's lines: a change, a key added or removed, unchanged writes, loads") {
  CHECK_EQ(dev::JournalLine({.tick = 7,
                             .data = cv::FlagSet{.name = "Boss_St03",
                                                 .map = cv::FlagMap::kBool,
                                                 .old = 0,
                                                 .now = 1,
                                                 .setter = cv::Setter::kSetGameProgress}}),
           "journal FlagSet tick=7 name=Boss_St03 map=BoolMap old=0 new=1 setter=SetGameProgress");
  CHECK_EQ(dev::JournalLine({.tick = 8,
                             .data = cv::FlagSet{.name = "None",
                                                 .map = cv::FlagMap::kValue,
                                                 .old = 0,
                                                 .now = std::nullopt,
                                                 .setter = cv::Setter::kNone}}),
           "journal FlagSet tick=8 name=None map=ValMap old=0 new=none setter=none");
  CHECK_EQ(dev::JournalLine({.tick = 9,
                             .data = cv::FlagSet{.name = "CountedVoiceNum",
                                                 .map = cv::FlagMap::kValue,
                                                 .old = std::nullopt,
                                                 .now = 2,
                                                 .setter = cv::Setter::kSetGameProgressInt}}),
           "journal FlagSet tick=9 name=CountedVoiceNum map=ValMap old=none new=2 "
           "setter=SetGameProgressInt");
  CHECK_EQ(
      dev::JournalLine(
          {.tick = 10,
           .data = cv::FlagWritesUnchanged{.count = 60, .setter = cv::Setter::kSetGameProgress}}),
      "journal FlagWritesUnchanged tick=10 count=60 setter=SetGameProgress");
  CHECK_EQ(dev::JournalLine(
               {.tick = 11,
                .data = cv::SaveLoaded{.via = "ToFieldAsHost_FromTitle_ViaDecidedSavedataToLoad"}}),
           "journal SaveLoaded tick=11 via=ToFieldAsHost_FromTitle_ViaDecidedSavedataToLoad");
  CHECK_EQ(dev::JournalLine({.tick = 12, .data = cv::SaveUnloaded{.via = ""}}),
           R"(journal SaveUnloaded tick=12 via="")");
  CHECK_EQ(dev::JournalLine({.tick = 13, .data = cv::NewGame{}}), "journal NewGame tick=13");
}

TEST_CASE("the flag journal omits the binding carrier's integer values") {
  CHECK_EQ(dev::JournalLine({.tick = 14,
                             .data = cv::FlagSet{.name = "CodeVeinAP_Binding_3",
                                                 .map = cv::FlagMap::kValue,
                                                 .old = 111213,
                                                 .now = 141516,
                                                 .setter = cv::Setter::kSetGameProgressInt}}),
           "journal FlagSet tick=14 name=CodeVeinAP_Binding_3 map=ValMap "
           "setter=SetGameProgressInt");
}

TEST_CASE("the journal logs each event the game layer emits, until it stops") {
  test::UseFakeHost();
  dev::StartJournal();
  ue::TaskQueue queue;
  queue.RunQueued();
  const auto emit = [&] {
    REQUIRE(queue.Run(
        [](ue::GameThread game_thread) {
          cv::Emit(game_thread, Death("BP_Player_C_1", "MainGame"));
        },
        std::chrono::seconds(1)));
  };
  emit();
  dev::StopJournal();
  emit();
  CHECK_EQ(test::Logged(), std::vector<std::string>{"info: journal PlayerDied tick=48211 "
                                                    "character=BP_Player_C_1 level=MainGame"});
}

}  // namespace

}  // namespace cvap
