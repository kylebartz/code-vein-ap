// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "support/fake_memory.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "base/memory.h"

namespace cvap::test {

FakeMemory::FakeMemory() { memory::SetSource(this); }
FakeMemory::~FakeMemory() { memory::SetSource(nullptr); }

memory::Address FakeMemory::Allocate(std::size_t size) {
  const memory::Address at = next_;
  regions_.emplace(at, std::vector<std::byte>(size));
  next_ += (size + 0x100) & ~std::size_t{0xF};  // a gap: a read past the end finds nothing
  return at;
}

std::span<const std::byte> FakeMemory::View(memory::Address address, std::size_t size) const {
  auto region = regions_.upper_bound(address);
  if (region == regions_.begin()) return {};
  region = std::prev(region);
  const memory::Address offset = address - region->first;
  if (offset + size > region->second.size()) return {};
  return std::span(region->second).subspan(offset, size);
}

std::span<std::byte> FakeMemory::Bytes(memory::Address address, std::size_t size) {
  const std::span<const std::byte> found = View(address, size);
  if (found.size() != size) throw std::out_of_range("fake memory: a write outside every region");
  auto region = std::prev(regions_.upper_bound(address));
  return std::span(region->second).subspan(address - region->first, size);
}

void FakeMemory::WriteBytes(memory::Address address, std::span<const std::byte> data) {
  const std::span<std::byte> to = Bytes(address, data.size());
  std::ranges::copy(data, to.begin());
}

void FakeMemory::WriteString(memory::Address address, std::string_view text) {
  for (std::size_t i = 0; i < text.size(); ++i) Write(address + i, text[i]);
  Write(address + text.size(), '\0');
}

void FakeMemory::WriteU16string(memory::Address address, std::u16string_view text) {
  for (std::size_t i = 0; i < text.size(); ++i) Write(address + (2 * i), text[i]);
  Write(address + (2 * text.size()), u'\0');
}

}  // namespace cvap::test
