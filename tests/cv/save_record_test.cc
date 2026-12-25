// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/save_record.h"

#include <cstdint>
#include <string>

#include "doctest/doctest.h"

namespace cvap::cv {

TEST_CASE("character binding reads only the occupied chunks in its slot") {
  const SaveRecord flags{{u"CodeVeinAP_Binding_Version", 1}, {u"CodeVeinAP_Binding_Slot", 2},
                         {u"CodeVeinAP_Binding_Length", 5},  {u"CodeVeinAP_Binding_0", 0x44434241},
                         {u"CodeVeinAP_Binding_1", 0x45},    {u"CodeVeinAP_Binding_2", -1}};
  const auto decoded = DecodeSaveRecord(2, flags);
  REQUIRE(decoded);
  REQUIRE(decoded->has_value());
  CHECK_EQ(**decoded, "ABCDE");
  CHECK_FALSE(DecodeSaveRecord(1, flags));

  auto unsupported = flags;
  unsupported[u"CodeVeinAP_Binding_Version"] = 2;
  const auto future_format = DecodeSaveRecord(2, unsupported);
  REQUIRE_FALSE(future_format);
  CHECK_EQ(future_format.error().message, "unsupported character binding format version");

  auto missing = flags;
  missing.erase(u"CodeVeinAP_Binding_1");
  CHECK_FALSE(DecodeSaveRecord(2, missing));
  missing.erase(u"CodeVeinAP_Binding_Length");
  CHECK_FALSE(DecodeSaveRecord(2, missing));
  REQUIRE(DecodeSaveRecord(2, {}));
  CHECK_FALSE(DecodeSaveRecord(2, {})->has_value());
}

TEST_CASE("character binding recognizes the cleared table from a legacy character switch") {
  // On Steam, switching from a bound character to an older save retained the
  // previous ValMap keys with zero values (research/save.md).
  SaveRecord record{{u"CodeVeinAP_Binding_Version", 0},
                    {u"CodeVeinAP_Binding_Slot", 0},
                    {u"CodeVeinAP_Binding_Length", 0}};
  // An encoded empty binding has 106 bytes, requiring 27 four-byte chunks.
  for (int index = 0; index < 27; ++index) {
    const auto digits = std::to_string(index);
    record.emplace(std::u16string(u"CodeVeinAP_Binding_").append(digits.begin(), digits.end()), 0);
  }
  CHECK(IsEmptySaveRecord(record));
  CHECK_FALSE(IsInvalidatedSaveRecord(record));
  const auto cleared = DecodeSaveRecord(3, record);
  REQUIRE(cleared);
  CHECK_FALSE(cleared->has_value());

  record[u"CodeVeinAP_Binding_Length"] = -1;
  CHECK_FALSE(IsEmptySaveRecord(record));
  CHECK(IsInvalidatedSaveRecord(record));
  CHECK_FALSE(DecodeSaveRecord(3, record));
  record[u"CodeVeinAP_Binding_Length"] = 0;
  record[u"CodeVeinAP_Binding_1"] = 65;
  CHECK_FALSE(DecodeSaveRecord(3, record));
  record[u"CodeVeinAP_Binding_1"] = 0;
  record.erase(u"CodeVeinAP_Binding_26");
  CHECK_FALSE(DecodeSaveRecord(3, record));

  record[u"CodeVeinAP_Binding_26"] = 0;
  record[u"CodeVeinAP_Binding_27"] = 0;
  record.erase(u"CodeVeinAP_Binding_0");
  CHECK_FALSE(DecodeSaveRecord(3, record));
}

TEST_CASE("character binding rejects invalid lengths and multiline payloads") {
  // The native carrier bound measured in research/save.md.
  constexpr int32_t kMeasuredCapacity = 4096;
  const auto encoded = EncodeSaveRecord(0, "ABCDE");
  REQUIRE(encoded);
  CHECK_EQ(encoded->at(u"CodeVeinAP_Binding_0"), 0x44434241);
  CHECK_EQ(encoded->at(u"CodeVeinAP_Binding_1"), 0x45);
  CHECK_FALSE(EncodeSaveRecord(0, "A\nB"));
  CHECK_FALSE(EncodeSaveRecord(0, std::string(kMeasuredCapacity + 1, 'A')));
  auto at_capacity = EncodeSaveRecord(0, std::string(kMeasuredCapacity, 'A'));
  REQUIRE(at_capacity);
  CHECK(DecodeSaveRecord(0, *at_capacity));

  // A complete oversized record, so rejection cannot be due to a missing chunk.
  (*at_capacity)[u"CodeVeinAP_Binding_Length"] = kMeasuredCapacity + 1;
  (*at_capacity)[u"CodeVeinAP_Binding_1024"] = 0x41;
  CHECK_FALSE(DecodeSaveRecord(0, *at_capacity));

  auto flags = *encoded;
  flags[u"CodeVeinAP_Binding_Length"] = -1;
  CHECK_FALSE(DecodeSaveRecord(0, flags));
  flags[u"CodeVeinAP_Binding_Length"] = 5;
  flags[u"CodeVeinAP_Binding_1"] = 0x4545;
  CHECK_FALSE(DecodeSaveRecord(0, flags));
}

}  // namespace cvap::cv
