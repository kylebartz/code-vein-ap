// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/containers.h"

#include <cstddef>
#include <cstdint>
#include <string>

#include "base/memory.h"

namespace cvap::ue {

namespace {

using memory::Read;

// TSparseArray (UE 4.18, research/engine.md, "Containers"): Data (a TArray) at +0, then
// AllocationFlags, a TBitArray with 4 inline words at +0x10, its heap words at +0x20 (null while
// the bits fit inline) and NumBits at +0x28; then FirstFreeIndex +0x30 and NumFreeIndices +0x34.
constexpr std::size_t kSparseBitsInline = 0x10;
constexpr std::size_t kSparseBitsHeap = 0x20;
constexpr std::size_t kSparseNumFree = 0x34;

}  // namespace

int FString::Length() const {
  const int num = Read<int32_t>(address_ + layout::kArrayNum);
  const auto data = Read<memory::Address>(address_ + layout::kArrayData);
  return data != 0 && num > 1 ? num - 1 : 0;
}

std::u16string FString::Wide() const {
  const int length = Length();
  const auto data = Read<memory::Address>(address_ + layout::kArrayData);
  std::u16string text(static_cast<std::size_t>(length), u'\0');
  for (int i = 0; i < length; ++i) {
    text[static_cast<std::size_t>(i)] = Read<char16_t>(data + (2 * static_cast<std::size_t>(i)));
  }
  return text;
}

int SparseSlots::Slots() const {
  const int num = Read<int32_t>(address_ + layout::kArrayNum);
  return num > 0 ? num : 0;
}

int SparseSlots::Num() const { return Slots() - Read<int32_t>(address_ + kSparseNumFree); }

bool SparseSlots::Occupied(int slot) const {
  const auto heap = Read<memory::Address>(address_ + kSparseBitsHeap);
  const memory::Address words = heap != 0 ? heap : address_ + kSparseBitsInline;
  const auto word = Read<uint32_t>(words + (4 * static_cast<std::size_t>(slot / 32)));
  return ((word >> (slot % 32)) & 1U) != 0;
}

memory::Address SparseSlots::At(int slot) const {
  return Read<memory::Address>(address_ + layout::kArrayData) +
         (static_cast<std::size_t>(slot) * element_size_);
}

int SparseSlots::NextOccupied(int slot) const {
  const int slots = Slots();
  while (slot < slots && !Occupied(slot)) ++slot;
  return slot < slots ? slot : slots;
}

}  // namespace cvap::ue
