// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/containers.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "doctest/doctest.h"

#include "base/memory.h"
#include "support/fake_memory.h"
#include "ue/fake_engine.h"
#include "ue/ue.h"

namespace cvap {

namespace {

using memory::Address;

// UE 4.18's layouts as research/engine.md ("Containers") records them from the live game: a
// TArray is Data, Num, Max; a TSparseArray is a TArray, then a TBitArray (4 inline words at +0x10,
// the heap words at +0x20 once there are more than 128 bits, NumBits +0x28, MaxBits +0x2C), then
// FirstFreeIndex +0x30 and NumFreeIndices +0x34. A TMap<FString, bool> element is 0x20 bytes with
// the value at 0x10; with an FName key, the value is at 8.
constexpr Address kArrayNum = 8;
constexpr Address kArrayMax = 12;
constexpr Address kBitsInline = 0x10;
constexpr Address kBitsHeap = 0x20;
constexpr Address kNumBits = 0x28;
constexpr Address kFirstFree = 0x30;
constexpr Address kNumFree = 0x34;
constexpr std::size_t kStringMapElement = 0x20;
constexpr std::size_t kStringMapValue = 0x10;

// An FString at `at` holding `text` (Num counts the NUL); "" has no buffer, as the engine's.
void WriteFString(test::FakeMemory& memory, Address at, std::u16string_view text) {
  if (text.empty()) return;
  const Address data = memory.Allocate((2 * text.size()) + 2);
  memory.WriteU16string(data, text);
  memory.Write(at, data);
  memory.Write<int32_t>(at + kArrayNum, static_cast<int32_t>(text.size() + 1));
  memory.Write<int32_t>(at + kArrayMax, static_cast<int32_t>(text.size() + 1));
}

// A sparse array at `at` with one slot per entry of `occupied` (false: a removed slot, its
// element left as free-list links), `element_size` bytes each. Returns the elements' address.
Address WriteSparse(test::FakeMemory& memory, Address at, std::size_t element_size,
                    const std::vector<bool>& occupied) {
  const std::size_t slots = occupied.size();
  const Address data = memory.Allocate((slots * element_size) + 8);
  memory.Write(at, data);
  memory.Write<int32_t>(at + kArrayNum, static_cast<int32_t>(slots));
  memory.Write<int32_t>(at + kArrayMax, static_cast<int32_t>(slots));

  // Up to 128 bits fit in the inline words; more go to the heap.
  const Address words = slots > 128 ? memory.Allocate(((slots + 31) / 32) * 4) : at + kBitsInline;
  if (slots > 128) memory.Write(at + kBitsHeap, words);
  int free = 0;
  int first_free = -1;
  for (std::size_t i = 0; i < slots; ++i) {
    if (!occupied[i]) {
      if (free++ == 0) first_free = static_cast<int>(i);
      continue;
    }
    const Address word = words + ((i / 32) * 4);
    memory.Write<uint32_t>(word, memory::Read<uint32_t>(word) | (1U << (i % 32)));
  }
  memory.Write<int32_t>(at + kNumBits, static_cast<int32_t>(slots));
  memory.Write<int32_t>(at + kFirstFree, first_free);
  memory.Write<int32_t>(at + kNumFree, free);
  return data;
}

}  // namespace

TEST_CASE("an FString's text, and an empty one") {
  test::FakeMemory memory;
  const Address flag = memory.Allocate(16);
  const Address empty = memory.Allocate(16);
  WriteFString(memory, flag, u"Boss_St02 Grüße");

  CHECK_EQ(ue::FString(flag).Length(), 15);
  CHECK_EQ(ue::FString(flag).Text(),
           "Boss_St02 Gr\xC3\xBC\xC3\x9F"
           "e");  // UTF-8 by hand
  CHECK_EQ(ue::FString(empty).Length(), 0);
  CHECK(ue::FString(empty).Text().empty());
}

TEST_CASE("an FString compared and copied in place") {
  test::FakeMemory memory;
  const Address flag = memory.Allocate(16);
  const Address empty = memory.Allocate(16);
  WriteFString(memory, flag, u"Boss_St02");

  CHECK(ue::FString(flag).Is(u"Boss_St02"));
  CHECK_FALSE(ue::FString(flag).Is(u"Boss_St03"));
  CHECK_FALSE(ue::FString(flag).Is(u"Boss_St0"));  // a prefix isn't the text
  CHECK_FALSE(ue::FString(flag).Is(u"Boss_St02x"));
  CHECK(ue::FString(empty).Is(u""));
  // ASCII text, as the catalog's keys are, compared the same way.
  CHECK(ue::FString(flag).Is(std::string_view("Boss_St02")));
  CHECK_FALSE(ue::FString(flag).Is(std::string_view("Boss_St03")));
  CHECK_FALSE(ue::FString(flag).Is(std::string_view("Boss_St0")));
  CHECK_FALSE(ue::FString(flag).Is(std::string_view("Boss_St02x")));
  CHECK_FALSE(ue::FString(flag).Is(std::string_view("")));
  CHECK(ue::FString(empty).Is(std::string_view("")));

  std::u16string whole(9, u'-');
  CHECK_EQ(ue::FString(flag).Copy(whole), 9);
  CHECK_EQ(whole, u"Boss_St02");
  // Too short: what fits, and the whole length, which says it didn't.
  std::u16string cut(4, u'-');
  CHECK_EQ(ue::FString(flag).Copy(cut), 9);
  CHECK_EQ(cut, u"Boss");
  std::u16string none(4, u'-');
  CHECK_EQ(ue::FString(empty).Copy(none), 0);
  CHECK_EQ(none, u"----");
}

TEST_CASE("a TArray's elements in order, and an empty one") {
  test::FakeMemory memory;
  const Address array = memory.Allocate(16);
  const Address data = memory.Allocate(12);
  for (int32_t i = 0; i < 3; ++i) {
    memory.Write<int32_t>(data + (4 * static_cast<Address>(i)), 10 + i);
  }
  memory.Write(array, data);
  memory.Write<int32_t>(array + kArrayNum, 3);
  memory.Write<int32_t>(array + kArrayMax, 4);

  const ue::TArray<int32_t> numbers(array, 4);
  REQUIRE_EQ(numbers.Num(), 3);
  CHECK_EQ(numbers[2], 12);
  std::vector<int32_t> seen;
  for (const int32_t n : numbers) seen.push_back(n);
  CHECK_EQ(seen, std::vector<int32_t>{10, 11, 12});

  const ue::TArray<int32_t> empty(memory.Allocate(16), 4);
  CHECK(empty.Empty());
  CHECK_EQ(empty.begin(), empty.end());
}

TEST_CASE("a TArray of FStrings and of object pointers") {
  test::FakeMemory memory;
  const Address strings = memory.Allocate(16);
  const Address string_data = memory.Allocate(32);
  WriteFString(memory, string_data, u"St02");
  WriteFString(memory, string_data + 16, u"St05");
  memory.Write(strings, string_data);
  memory.Write<int32_t>(strings + kArrayNum, 2);

  const ue::TArray<ue::FString> names(strings, 16);
  REQUIRE_EQ(names.Num(), 2);
  CHECK_EQ(names[0].Text(), "St02");
  CHECK_EQ(names[1].Text(), "St05");

  const Address objects = memory.Allocate(16);
  const Address object_data = memory.Allocate(16);
  memory.Write<Address>(object_data, 0x7FF6'0000'1000);
  memory.Write<Address>(object_data + 8, 0);
  memory.Write(objects, object_data);
  memory.Write<int32_t>(objects + kArrayNum, 2);

  const ue::TArray<ue::Object> pointers(objects, 8);
  CHECK_EQ(pointers[0].Address(), 0x7FF6'0000'1000);
  CHECK_FALSE(pointers[1]);
}

TEST_CASE("a TMap<FString, bool> skips removed slots, in slot order") {
  test::FakeMemory memory;
  const Address map = memory.Allocate(0x50);
  const std::vector<bool> occupied = {true, false, true, false, true};
  const Address data = WriteSparse(memory, map, kStringMapElement, occupied);
  const std::vector<std::pair<std::u16string, bool>> entries = {{u"Reached_St17", true},
                                                                {u"(removed)", false},
                                                                {u"e00450", false},
                                                                {u"(removed)", true},
                                                                {u"Boss_St02", true}};
  for (std::size_t i = 0; i < entries.size(); ++i) {
    // A removed slot's text stays behind, as freed memory would: it must not be read.
    const Address element = data + (i * kStringMapElement);
    WriteFString(memory, element, entries[i].first);
    memory.Write<uint8_t>(element + kStringMapValue, entries[i].second ? 1 : 0);
  }

  const ue::TMap<ue::FString, bool> flags(
      map, {.value_offset = kStringMapValue, .element_size = kStringMapElement});
  CHECK_EQ(flags.Num(), 3);
  std::vector<std::pair<std::string, bool>> seen;
  for (const auto& [key, value] : flags) seen.emplace_back(key.Text(), value);
  const std::vector<std::pair<std::string, bool>> expected = {
      {"Reached_St17", true}, {"e00450", false}, {"Boss_St02", true}};
  CHECK_EQ(seen, expected);
}

TEST_CASE("a TMap's slots read one by one, removed ones included") {
  test::FakeMemory memory;
  const Address map = memory.Allocate(0x50);
  const Address data = WriteSparse(memory, map, kStringMapElement, {true, false, true});
  WriteFString(memory, data, u"Boss_St02");
  memory.Write<int32_t>(data + kStringMapValue, 3);
  WriteFString(memory, data + (2 * kStringMapElement), u"CountedVoiceNum");
  memory.Write<int32_t>(data + (2 * kStringMapElement) + kStringMapValue, 15);

  const ue::TMap<ue::FString, int32_t> values(
      map, {.value_offset = kStringMapValue, .element_size = kStringMapElement});
  CHECK_EQ(values.Slots(), 3);
  CHECK(values.Occupied(0));
  CHECK_FALSE(values.Occupied(1));
  CHECK(values.Occupied(2));
  CHECK_EQ(values.At(2).key.Text(), "CountedVoiceNum");
  CHECK_EQ(values.At(2).value, 15);
  CHECK_EQ(values.At(0).value, 3);
}

TEST_CASE("a map past 128 slots keeps its bits on the heap") {
  test::FakeMemory memory;
  const Address map = memory.Allocate(0x50);
  // 130 slots, the last two occupied, the rest removed: the bits for 128 and 129 are in the heap
  // words' fifth word.
  std::vector<bool> occupied(130, false);
  occupied[128] = occupied[129] = true;
  const Address data = WriteSparse(memory, map, 16, occupied);
  memory.Write<int32_t>(data + (Address{128} * 16) + 8, 7);  // FName key, int32 value at 8
  memory.Write<int32_t>(data + (Address{129} * 16) + 8, 9);

  const ue::TMap<ue::FName, int32_t> values(map, {.value_offset = 8, .element_size = 16});
  CHECK_EQ(values.Num(), 2);
  std::vector<int32_t> seen;
  for (const auto& entry : values) seen.push_back(entry.value);
  CHECK_EQ(seen, std::vector<int32_t>{7, 9});
}

TEST_CASE("an empty map and an empty set have no entries") {
  test::FakeMemory memory;
  const ue::TMap<ue::FString, bool> map(memory.Allocate(0x50),
                                        {.value_offset = 0x10, .element_size = 0x20});
  CHECK(map.Empty());
  CHECK_EQ(map.begin(), map.end());

  const ue::TSet<int32_t> set(memory.Allocate(0x50), {.element_size = 12});
  CHECK(set.Empty());
  CHECK_EQ(set.begin(), set.end());
}

TEST_CASE("a TSet's elements, a removed one left out") {
  test::FakeMemory memory;
  const Address set = memory.Allocate(0x50);
  // TSetElement<int32>: the value, then HashNextId and HashIndex: 12 bytes.
  const Address data = WriteSparse(memory, set, 12, {false, true, true});
  memory.Write<int32_t>(data + 12, 40);
  memory.Write<int32_t>(data + 24, 41);

  const ue::TSet<int32_t> numbers(set, {.element_size = 12});
  CHECK_EQ(numbers.Num(), 2);
  std::vector<int32_t> seen;
  for (const int32_t n : numbers) seen.push_back(n);
  CHECK_EQ(seen, std::vector<int32_t>{40, 41});
}

TEST_CASE("an FName element reads as its text") {
  test::FakeMemory memory;
  test::FakeEngine fake(memory);
  ue::SetGlobals(fake.Globals());
  const Address at = memory.Allocate(8);
  memory.Write<int32_t>(at, fake.Name("St02"));
  memory.Write<int32_t>(at + 4, 2);  // Number 2: _1

  const ue::FName name = ue::Element<ue::FName>::Read(at);
  CHECK_EQ(name.Text(), "St02_1");
}

}  // namespace cvap
