// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "dev/journal.h"

#include <chrono>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "doctest/doctest.h"

#include "cv/events.h"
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
