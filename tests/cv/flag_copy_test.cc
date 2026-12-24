// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/flag_copy.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "doctest/doctest.h"

#include "cv/fake_table.h"

namespace cvap {

namespace {

using cv::FlagCopy;
using cv::FlagMap;
using cv::FlagSet;
using cv::Setter;
using test::FakeTable;
using test::Slots;
using test::With;

// Takes the copy: a pass that reports nothing, run to its end.
void Take(FlagCopy& copy, const FakeTable& table) {
  copy.StartPass(false);
  std::vector<FlagSet> changes;
  REQUIRE(copy.PassStep(table.Maps(), 10'000, changes));
  REQUIRE(changes.empty());
  REQUIRE(copy.Taken());
}

std::vector<FlagSet> Pass(FlagCopy& copy, const FakeTable& table) {
  copy.StartPass(true);
  std::vector<FlagSet> changes;
  REQUIRE(copy.PassStep(table.Maps(), 10'000, changes));
  return changes;
}

FlagCopy::Write Bool(std::u16string_view symbol) {
  return {.symbol = symbol, .map = FlagMap::kBool, .setter = Setter::kSetGameProgress};
}

void CheckSet(const FlagSet& got, const FlagSet& expected) {
  CHECK_EQ(got.name, expected.name);
  CHECK_EQ(got.map, expected.map);
  CHECK_EQ(got.old, expected.old);
  CHECK_EQ(got.now, expected.now);
  CHECK_EQ(got.setter, expected.setter);
}

// A table like the game's at a Mistle (research/engine.md, "The progress flags: setters and
// loads"): Boss_ flags in BoolMap, CountedVoiceNum and a key "None" in ValMap.
const Slots kBools = {{{u"Boss_St02", 1}}, {{u"Boss_St03", 0}}, std::nullopt, {{u"e00450", 1}}};
const Slots kValues = {{{u"CountedVoiceNum", 15}}, {{u"None", 0}}};

}  // namespace

TEST_CASE("taking the copy reports nothing and holds every key") {
  FakeTable table;
  table.Set(FlagMap::kBool, kBools);
  table.Set(FlagMap::kValue, kValues);
  FlagCopy copy;
  CHECK_FALSE(copy.Taken());

  Take(copy, table);
  CHECK_EQ(copy.Size(FlagMap::kBool), 3);
  CHECK_EQ(copy.Size(FlagMap::kValue), 2);
}

TEST_CASE("a write that changed its flag is reported with its setter; a rewrite is not") {
  FakeTable table;
  table.Set(FlagMap::kBool, kBools);
  table.Set(FlagMap::kValue, kValues);
  FlagCopy copy;
  Take(copy, table);

  // The Mistle's rest writes each Boss_ flag with the value it holds.
  std::vector<FlagSet> changes;
  CHECK_EQ(copy.Compare(table.Maps(), Bool(u"Boss_St02"), changes), FlagCopy::Compared::kUnchanged);
  CHECK(changes.empty());

  table.Set(FlagMap::kBool, With(kBools, 1, 1));
  CHECK_EQ(copy.Compare(table.Maps(), Bool(u"Boss_St03"), changes), FlagCopy::Compared::kChanged);
  REQUIRE_EQ(changes.size(), 1);
  CheckSet(changes[0], {.name = "Boss_St03",
                        .map = FlagMap::kBool,
                        .old = 0,
                        .now = 1,
                        .setter = Setter::kSetGameProgress});

  // The copy now holds it: the same write again changes nothing, and neither does a pass.
  changes.clear();
  CHECK_EQ(copy.Compare(table.Maps(), Bool(u"Boss_St03"), changes), FlagCopy::Compared::kUnchanged);
  CHECK(Pass(copy, table).empty());

  table.Set(FlagMap::kValue, With(kValues, 0, 16));
  const FlagCopy::Write voice{
      .symbol = u"CountedVoiceNum", .map = FlagMap::kValue, .setter = Setter::kSetGameProgressInt};
  CHECK_EQ(copy.Compare(table.Maps(), voice, changes), FlagCopy::Compared::kChanged);
  REQUIRE_EQ(changes.size(), 1);
  CheckSet(changes[0], {.name = "CountedVoiceNum",
                        .map = FlagMap::kValue,
                        .old = 15,
                        .now = 16,
                        .setter = Setter::kSetGameProgressInt});
}

TEST_CASE("a write's value is the table's: one the game diverted elsewhere changed nothing") {
  FakeTable table;
  table.Set(FlagMap::kBool, kBools);
  table.Set(FlagMap::kValue, kValues);
  FlagCopy copy;
  Take(copy, table);

  // SetGameProgress(Boss_St03, true) went to TempBoolMap: BoolMap still holds 0.
  std::vector<FlagSet> changes;
  CHECK_EQ(copy.Compare(table.Maps(), Bool(u"Boss_St03"), changes), FlagCopy::Compared::kUnchanged);
  CHECK(changes.empty());
}

TEST_CASE("a symbol the copy doesn't have is left to a pass, which names its setter") {
  FakeTable table;
  table.Set(FlagMap::kBool, kBools);
  table.Set(FlagMap::kValue, kValues);
  FlagCopy copy;
  Take(copy, table);

  Slots picked = kBools;
  picked[2] = {u"ItemPickup_St02_010", 1};  // the free slot, as the game's add takes it
  table.Set(FlagMap::kBool, picked);
  std::vector<FlagSet> changes;
  CHECK_EQ(copy.Compare(table.Maps(), Bool(u"ItemPickup_St02_010"), changes),
           FlagCopy::Compared::kUnknown);
  CHECK(changes.empty());

  changes = Pass(copy, table);
  REQUIRE_EQ(changes.size(), 1);
  CheckSet(changes[0], {.name = "ItemPickup_St02_010",
                        .map = FlagMap::kBool,
                        .old = std::nullopt,
                        .now = 1,
                        .setter = Setter::kSetGameProgress});
  CHECK_EQ(copy.Size(FlagMap::kBool), 4);
  CHECK_EQ(copy.Compare(table.Maps(), Bool(u"ItemPickup_St02_010"), changes),
           FlagCopy::Compared::kUnchanged);
}

TEST_CASE("a pass reports what changed with no hook: a value, a key removed, a key added") {
  FakeTable table;
  table.Set(FlagMap::kBool, kBools);
  table.Set(FlagMap::kValue, kValues);
  FlagCopy copy;
  Take(copy, table);

  // What a new game does to the table (research/engine.md): BoolMap's flags cleared, ValMap's
  // CountedVoiceNum to 0 and its key None removed, through no setter.
  table.Set(FlagMap::kBool,
            {{{u"Boss_St02", 0}}, {{u"Boss_St03", 0}}, std::nullopt, {{u"e00450", 0}}});
  table.Set(FlagMap::kValue, {{{u"CountedVoiceNum", 0}}, std::nullopt, {{u"Added", 2}}});
  const std::vector<FlagSet> changes = Pass(copy, table);
  REQUIRE_EQ(changes.size(), 5);
  CheckSet(changes[0], {.name = "Boss_St02", .map = FlagMap::kBool, .old = 1, .now = 0});
  CheckSet(changes[1], {.name = "e00450", .map = FlagMap::kBool, .old = 1, .now = 0});
  CheckSet(changes[2], {.name = "CountedVoiceNum", .map = FlagMap::kValue, .old = 15, .now = 0});
  CheckSet(changes[3], {.name = "Added", .map = FlagMap::kValue, .old = std::nullopt, .now = 2});
  CheckSet(changes[4], {.name = "None", .map = FlagMap::kValue, .old = 0, .now = std::nullopt});
  CHECK_EQ(copy.Size(FlagMap::kValue), 2);
}

TEST_CASE("keys that moved to other slots are no change, and their writes still compare") {
  FakeTable table;
  table.Set(FlagMap::kBool, kBools);
  table.Set(FlagMap::kValue, kValues);
  FlagCopy copy;
  Take(copy, table);

  // A rehash or a compaction: Boss_St02 to a later slot, e00450 to an earlier one, past the end.
  table.Set(
      FlagMap::kBool,
      {{{u"e00450", 1}}, {{u"Boss_St03", 0}}, std::nullopt, std::nullopt, {{u"Boss_St02", 1}}});
  CHECK(Pass(copy, table).empty());
  CHECK_EQ(copy.Size(FlagMap::kBool), 3);

  std::vector<FlagSet> changes;
  CHECK_EQ(copy.Compare(table.Maps(), Bool(u"Boss_St02"), changes), FlagCopy::Compared::kUnchanged);
  table.Set(
      FlagMap::kBool,
      {{{u"e00450", 0}}, {{u"Boss_St03", 0}}, std::nullopt, std::nullopt, {{u"Boss_St02", 1}}});
  CHECK_EQ(copy.Compare(table.Maps(), Bool(u"e00450"), changes), FlagCopy::Compared::kChanged);
  REQUIRE_EQ(changes.size(), 1);
  CheckSet(changes[0], {.name = "e00450",
                        .map = FlagMap::kBool,
                        .old = 1,
                        .now = 0,
                        .setter = Setter::kSetGameProgress});
}

TEST_CASE("a write of a key the table moved since the last pass is left to the next") {
  FakeTable table;
  table.Set(FlagMap::kBool, kBools);
  table.Set(FlagMap::kValue, kValues);
  FlagCopy copy;
  Take(copy, table);

  table.Set(FlagMap::kBool,
            {{{u"Boss_St03", 1}}, {{u"Boss_St02", 1}}, std::nullopt, {{u"e00450", 1}}});
  std::vector<FlagSet> changes;
  CHECK_EQ(copy.Compare(table.Maps(), Bool(u"Boss_St03"), changes), FlagCopy::Compared::kUnknown);
  changes = Pass(copy, table);
  REQUIRE_EQ(changes.size(), 1);
  CheckSet(changes[0], {.name = "Boss_St03",
                        .map = FlagMap::kBool,
                        .old = 0,
                        .now = 1,
                        .setter = Setter::kSetGameProgress});
}

TEST_CASE("a pass runs in steps of the slots asked for, and sees changes made between them") {
  FakeTable table;
  Slots many;
  for (int i = 0; i < 200; ++i) {  // Flag + a letter + a letter: FlagAa to FlagRh
    std::u16string name = u"Flag";
    name += static_cast<char16_t>(u'A' + (i % 26));
    name += static_cast<char16_t>(u'a' + (i / 26));
    many.emplace_back(std::pair{std::move(name), 0});
  }
  table.Set(FlagMap::kBool, many);
  table.Set(FlagMap::kValue, kValues);
  FlagCopy copy;
  Take(copy, table);
  CHECK_EQ(copy.Size(FlagMap::kBool), 200);

  copy.StartPass(true);
  std::vector<FlagSet> changes;
  CHECK_FALSE(copy.PassStep(table.Maps(), 64, changes));  // slots 0 to 63
  // Slot 10 behind the pass (the next pass's), 150 ahead of it.
  many = With(With(many, 10, 1), 150, 1);
  table.Set(FlagMap::kBool, many);
  CHECK_FALSE(copy.PassStep(table.Maps(), 64, changes));
  CHECK_FALSE(copy.PassStep(table.Maps(), 64, changes));
  CHECK(copy.Passing());
  // The last 8 of BoolMap and ValMap's 2.
  CHECK(copy.PassStep(table.Maps(), 64, changes));
  CHECK_FALSE(copy.Passing());
  REQUIRE_EQ(changes.size(), 1);
  CHECK_EQ(changes[0].name, "FlagUf");

  changes = Pass(copy, table);
  REQUIRE_EQ(changes.size(), 1);
  CHECK_EQ(changes[0].name, "FlagKa");
}

TEST_CASE("a write between the two maps' ends of a pass, after BoolMap shrank, is left to it") {
  FakeTable table;
  table.Set(FlagMap::kBool, kBools);
  table.Set(FlagMap::kValue, kValues);
  FlagCopy copy;
  Take(copy, table);

  table.Set(FlagMap::kBool, {{{u"e00450", 1}}});  // 4 slots to 1: e00450 moved from slot 3
  copy.StartPass(true);
  std::vector<FlagSet> changes;
  CHECK_FALSE(copy.PassStep(table.Maps(), 4, changes));  // BoolMap's slots, its end next
  CHECK_FALSE(copy.PassStep(table.Maps(), 1, changes));  // BoolMap ended, a slot of ValMap
  CHECK_EQ(copy.Compare(table.Maps(), Bool(u"e00450"), changes), FlagCopy::Compared::kUnknown);
  CHECK(copy.PassStep(table.Maps(), 10, changes));
  CHECK_EQ(copy.Compare(table.Maps(), Bool(u"e00450"), changes), FlagCopy::Compared::kUnchanged);
}

TEST_CASE("a pass asked to report while one that takes the copy runs reports") {
  FakeTable table;
  table.Set(FlagMap::kBool, kBools);
  table.Set(FlagMap::kValue, kValues);
  FlagCopy copy;
  Take(copy, table);

  copy.StartPass(false);
  copy.StartPass(true);
  table.Set(FlagMap::kBool, With(kBools, 1, 1));
  std::vector<FlagSet> changes;
  REQUIRE(copy.PassStep(table.Maps(), 10'000, changes));
  CHECK_EQ(changes.size(), 1);
}

TEST_CASE("a dropped copy compares nothing until a pass takes it again") {
  FakeTable table;
  table.Set(FlagMap::kBool, kBools);
  table.Set(FlagMap::kValue, kValues);
  FlagCopy copy;
  Take(copy, table);
  copy.StartPass(true);

  copy.Drop();
  CHECK_FALSE(copy.Taken());
  CHECK_FALSE(copy.Passing());
  CHECK_EQ(copy.Size(FlagMap::kBool), 0);
  std::vector<FlagSet> changes;
  CHECK_EQ(copy.Compare(table.Maps(), Bool(u"Boss_St02"), changes), FlagCopy::Compared::kUnknown);

  // A new game's table, taken without reporting.
  table.Set(FlagMap::kBool, {{{u"Boss_St02", 0}}});
  Take(copy, table);
  CHECK_EQ(copy.Size(FlagMap::kBool), 1);
}

}  // namespace cvap
