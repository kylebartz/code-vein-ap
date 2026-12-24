// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/flag_journal.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "doctest/doctest.h"

#include "cv/events.h"
#include "cv/fake_table.h"
#include "cv/flag_copy.h"
#include "cv/flow.h"
#include "ue/game_thread.h"

namespace cvap {

namespace {

using cv::CopyAction;
using cv::FlagJournal;
using cv::FlagMap;
using cv::Setter;
using test::FakeTable;
using test::With;

// A table like the game's at a Mistle (research/engine.md, "The progress flags: setters and
// loads"): Boss_ flags in BoolMap, CountedVoiceNum and a key "None" in ValMap.
const test::Slots kBools = {{{u"Boss_St02", 1}}, {{u"Boss_St03", 0}}, {{u"e00450", 1}}};
const test::Slots kValues = {{{u"CountedVoiceNum", 15}}, {{u"None", 0}}};

cv::FlowChange Change(CopyAction copy) {
  return {.state = "FieldAsHost", .via = "", .event = std::nullopt, .copy = copy};
}

// The events in one line each: "<tick> FlagSet <name> <old>-><new> <setter>" or
// "<tick> Unchanged <count> <setter>".
std::string SetterName(Setter setter) {
  switch (setter) {
    case Setter::kSetGameProgress:
      return "SetGameProgress";
    case Setter::kSetGameProgressInt:
      return "SetGameProgressInt";
    case Setter::kNone:
      break;
  }
  return "none";
}
std::string Value(const std::optional<int32_t>& value) {
  return value ? std::to_string(*value) : "none";
}
std::vector<std::string> Describe(const std::vector<cv::Event>& events) {
  std::vector<std::string> lines;
  for (const cv::Event& event : events) {
    std::string line = std::to_string(event.tick);
    if (const auto* set = std::get_if<cv::FlagSet>(&event.data)) {
      line += " FlagSet " + set->name + " " + Value(set->old) + "->" + Value(set->now) + " " +
              SetterName(set->setter);
    } else if (const auto* unchanged = std::get_if<cv::FlagWritesUnchanged>(&event.data)) {
      line +=
          " Unchanged " + std::to_string(unchanged->count) + " " + SetterName(unchanged->setter);
    }
    lines.push_back(line);
  }
  return lines;
}

// The journal and a table, with the copy taken as at a load: the world entered, a pass to its end.
struct Journal {
  FakeTable table;
  FlagJournal journal;
  uint64_t tick = 1000;

  Journal() {
    table.Set(FlagMap::kBool, kBools);
    table.Set(FlagMap::kValue, kValues);
    const FlagJournal::Jobs jobs = journal.OnTick(Change(CopyAction::kRetake), true, tick);
    REQUIRE(jobs.pass);
    REQUIRE(Pass().empty());
    REQUIRE(journal.Seen().taken);
  }

  void Write(std::u16string_view symbol, FlagMap map = FlagMap::kBool) {
    journal.Record(table.String(symbol), map,
                   map == FlagMap::kBool ? Setter::kSetGameProgress : Setter::kSetGameProgressInt,
                   tick);
  }
  // The writes job, to its end, in the world unless `in_field` is false.
  std::vector<std::string> CompareAll(bool in_field = true) {
    std::vector<cv::Event> events;
    while (journal.CompareWrites(table.Maps(), in_field, events) == ue::Step::kMore) {
    }
    return Describe(events);
  }
  // The pass job, to its end, in the world unless `in_field` is false.
  std::vector<std::string> Pass(bool in_field = true) {
    std::vector<cv::Event> events;
    while (journal.PassStep(table.Maps(), in_field, tick, events) == ue::Step::kMore) {
    }
    return Describe(events);
  }
};

}  // namespace

TEST_CASE("a Mistle's rewrites are one count per setter, with the first write's tick") {
  Journal j;
  for (int i = 0; i < 60; ++i) j.Write(i % 2 == 0 ? u"Boss_St02" : u"Boss_St03");
  ++j.tick;
  j.Write(u"CountedVoiceNum", FlagMap::kValue);
  j.Write(u"Boss_St02");
  ++j.tick;
  j.Write(u"CountedVoiceNum", FlagMap::kValue);

  CHECK(j.journal.OnTick(std::nullopt, true, j.tick).writes);
  CHECK_EQ(j.CompareAll(), std::vector<std::string>{"1000 Unchanged 61 SetGameProgress",
                                                    "1001 Unchanged 2 SetGameProgressInt"});
  const cv::FlagWrites seen = j.journal.Seen();
  CHECK_EQ(seen.recorded, 63);
  CHECK_EQ(seen.unchanged, 63);
  CHECK_EQ(seen.changed, 0);
}

TEST_CASE("a write that changed its flag is a FlagSet with its setter and tick") {
  Journal j;
  j.table.Set(FlagMap::kBool, With(kBools, 1, 1));
  j.Write(u"Boss_St03");
  j.Write(u"Boss_St03");  // the same value again: no change any more

  CHECK(j.journal.OnTick(std::nullopt, true, j.tick).writes);
  CHECK_EQ(j.CompareAll(), std::vector<std::string>{"1000 FlagSet Boss_St03 0->1 SetGameProgress",
                                                    "1000 Unchanged 1 SetGameProgress"});
}

TEST_CASE("writes between two states, or before the copy, are counted outside and not compared") {
  Journal j;
  j.table.Set(FlagMap::kBool, With(kBools, 1, 1));
  j.Write(u"Boss_St03");
  CHECK(j.journal.OnTick(std::nullopt, false, j.tick).writes);
  CHECK(j.CompareAll(false).empty());
  CHECK_EQ(j.journal.Seen().outside, 1);

  // The title drops the copy: a write then isn't compared, in the world or not.
  static_cast<void>(j.journal.OnTick(Change(CopyAction::kDrop), true, j.tick));
  j.Write(u"Boss_St02");
  CHECK(j.journal.OnTick(std::nullopt, true, j.tick).writes);
  CHECK(j.CompareAll().empty());
  CHECK_EQ(j.journal.Seen().outside, 2);
}

TEST_CASE("a load takes the copy without reporting; a transition back compares and reports") {
  Journal j;
  // A save's flags copied in through the table's own setters, then the world entered: retaken.
  j.table.Set(FlagMap::kBool, With(kBools, 0, 0));
  CHECK(j.journal.OnTick(Change(CopyAction::kRetake), true, j.tick).pass);
  CHECK(j.Pass().empty());

  // Changed during a transition with no hook, then back in the world: reported, with no setter.
  j.table.Set(FlagMap::kBool, With(kBools, 2, 0));
  CHECK(j.journal.OnTick(Change(CopyAction::kCompare), true, j.tick).pass);
  CHECK_EQ(j.Pass(), std::vector<std::string>{"1000 FlagSet Boss_St02 0->1 none",
                                              "1000 FlagSet e00450 1->0 none"});
}

TEST_CASE("a pass every 300 ticks in the world finds a change no hook saw") {
  Journal j;
  j.table.Set(FlagMap::kValue, With(kValues, 0, 16));
  CHECK_FALSE(j.journal.OnTick(std::nullopt, true, j.tick + 299).pass);
  CHECK_FALSE(j.journal.OnTick(std::nullopt, false, j.tick + 300).pass);  // not outside the world
  j.tick += 300;
  CHECK(j.journal.OnTick(std::nullopt, true, j.tick).pass);
  CHECK_FALSE(j.journal.OnTick(std::nullopt, true, j.tick).pass);  // queued once until it ends
  CHECK_EQ(j.Pass(), std::vector<std::string>{"1300 FlagSet CountedVoiceNum 15->16 none"});
  CHECK_EQ(j.journal.Seen().passes, 2);  // the load's and this one
}

TEST_CASE("a symbol the copy lacks starts a pass, which names the hook's setter") {
  Journal j;
  j.table.Set(FlagMap::kBool,
              {{{u"Boss_St02", 1}}, {{u"Boss_St03", 0}}, {{u"e00450", 1}}, {{u"IAF_St02_010", 1}}});
  j.Write(u"IAF_St02_010");
  CHECK(j.journal.OnTick(std::nullopt, true, j.tick).writes);
  CHECK(j.CompareAll().empty());
  CHECK(j.journal.OnTick(std::nullopt, true, j.tick).pass);
  CHECK_EQ(j.Pass(), std::vector<std::string>{"1000 FlagSet IAF_St02_010 none->1 SetGameProgress"});
  CHECK_EQ(j.journal.Seen().unknown, 1);
}

TEST_CASE("writes past what a tick holds are dropped, and a pass finds what they changed") {
  Journal j;
  for (std::size_t i = 0; i < FlagJournal::kMaxPending; ++i) j.Write(u"Boss_St02");
  j.table.Set(FlagMap::kBool, With(kBools, 1, 1));
  j.Write(u"Boss_St03");  // the one too many
  CHECK_EQ(j.journal.Seen().dropped, 1);

  CHECK(j.journal.OnTick(std::nullopt, true, j.tick).writes);
  CHECK_EQ(j.CompareAll(), std::vector<std::string>{"1000 Unchanged 512 SetGameProgress",
                                                    "1000 Unchanged 512 SetGameProgress"});
  CHECK(j.journal.OnTick(std::nullopt, true, j.tick).pass);
  CHECK_EQ(j.Pass(), std::vector<std::string>{"1000 FlagSet Boss_St03 0->1 none"});
}

TEST_CASE("a symbol longer than the journal keeps is left to a pass") {
  Journal j;
  const std::u16string longest(FlagJournal::kSymbolChars + 1, u'x');
  j.Write(longest);
  CHECK(j.journal.OnTick(std::nullopt, true, j.tick).writes);
  CHECK(j.CompareAll().empty());
  CHECK_EQ(j.journal.Seen().unknown, 1);
  CHECK(j.journal.OnTick(std::nullopt, true, j.tick).pass);
}

TEST_CASE("the writes job is asked for once, and again once it has ended") {
  Journal j;
  j.Write(u"Boss_St02");
  CHECK(j.journal.OnTick(std::nullopt, true, j.tick).writes);
  j.Write(u"Boss_St02");
  CHECK_FALSE(j.journal.OnTick(std::nullopt, true, j.tick).writes);
  CHECK_EQ(j.CompareAll(), std::vector<std::string>{"1000 Unchanged 2 SetGameProgress"});
  CHECK_FALSE(j.journal.OnTick(std::nullopt, true, j.tick).writes);  // nothing recorded
  j.Write(u"Boss_St02");
  CHECK(j.journal.OnTick(std::nullopt, true, j.tick).writes);
}

TEST_CASE("a pass run before the writes job reports a hook's change with its setter and tick") {
  Journal j;
  j.tick += FlagJournal::kTicksBetweenPasses;
  j.table.Set(FlagMap::kBool, With(kBools, 1, 1));
  j.Write(u"Boss_St03");
  const FlagJournal::Jobs jobs = j.journal.OnTick(std::nullopt, true, j.tick);
  REQUIRE(jobs.writes);
  REQUIRE(jobs.pass);

  ++j.tick;  // the pass's step in a later tick than the write
  CHECK_EQ(j.Pass(), std::vector<std::string>{"1300 FlagSet Boss_St03 0->1 SetGameProgress"});
  CHECK(j.CompareAll().empty());
  CHECK_EQ(j.journal.Seen().found, 0);
}

}  // namespace cvap
