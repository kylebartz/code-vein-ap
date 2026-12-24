// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/fake_table.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/memory.h"
#include "cv/flag_copy.h"
#include "ue/containers.h"

namespace cvap::test {

namespace {

using memory::Address;

// UE 4.18's layouts as research/engine.md ("Containers") records them from the live game: a
// TSparseArray is a TArray (Data, Num, Max), its TBitArray's 4 inline words at +0x10, the heap
// words at +0x20 past 128 bits, NumBits +0x28, then FirstFreeIndex +0x30 and NumFreeIndices +0x34;
// a TMap<FString, bool> or <FString, int32> element is 0x20 bytes with the value at 0x10.
constexpr Address kArrayNum = 8;
constexpr Address kBitsInline = 0x10;
constexpr Address kBitsHeap = 0x20;
constexpr Address kNumFree = 0x34;
constexpr std::size_t kElement = 0x20;
constexpr std::size_t kValue = 0x10;

}  // namespace

FakeTable::FakeTable() : bools_(memory_.Allocate(0x50)), values_(memory_.Allocate(0x50)) {}

void FakeTable::Set(cv::FlagMap map, const Slots& slots) {
  Write(map == cv::FlagMap::kBool ? bools_ : values_, slots);
}

cv::ProgressMaps FakeTable::Maps() const {
  return {.bools = ue::TMap<ue::FString, bool>(bools_,
                                               {.value_offset = kValue, .element_size = kElement}),
          .values = ue::TMap<ue::FString, int32_t>(
              values_, {.value_offset = kValue, .element_size = kElement})};
}

ue::FString FakeTable::String(std::u16string_view text) {
  const Address string = memory_.Allocate(16);
  const Address data = memory_.Allocate((2 * text.size()) + 2);
  memory_.WriteU16string(data, text);
  memory_.Write(string, data);
  memory_.Write<int32_t>(string + kArrayNum, static_cast<int32_t>(text.size() + 1));
  return ue::FString(string);
}

void FakeTable::Write(Address map, const Slots& slots) {
  const Address data = memory_.Allocate((slots.size() * kElement) + 8);
  memory_.Write(map, data);
  memory_.Write<int32_t>(map + kArrayNum, static_cast<int32_t>(slots.size()));
  const std::size_t word_count = (slots.size() + 31) / 32;
  const Address words = slots.size() > 128 ? memory_.Allocate(word_count * 4) : map + kBitsInline;
  for (std::size_t word = 0; word < 4; ++word) {
    memory_.Write<uint32_t>(map + kBitsInline + (word * 4), 0);
  }
  memory_.Write<Address>(map + kBitsHeap, slots.size() > 128 ? words : 0);
  int free = 0;
  for (std::size_t slot = 0; slot < slots.size(); ++slot) {
    const std::optional<std::pair<std::u16string, int32_t>>& entry = slots[slot];
    if (!entry) {
      ++free;
      continue;
    }
    const auto& [key, value] = *entry;
    const Address word = words + ((slot / 32) * 4);
    memory_.Write<uint32_t>(word, memory::Read<uint32_t>(word) | (1U << (slot % 32)));
    const Address element = data + (slot * kElement);
    const Address text = memory_.Allocate((2 * key.size()) + 2);
    memory_.WriteU16string(text, key);
    memory_.Write(element, text);
    memory_.Write<int32_t>(element + kArrayNum, static_cast<int32_t>(key.size() + 1));
    memory_.Write<int32_t>(element + kValue, value);
  }
  memory_.Write<int32_t>(map + kNumFree, free);
}

Slots With(Slots slots, std::size_t at, int32_t value) {
  if (std::optional<std::pair<std::u16string, int32_t>>& entry = slots.at(at)) {
    entry->second = value;
  }
  return slots;
}

}  // namespace cvap::test
