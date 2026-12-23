#include "support/fake_memory.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "base/memory.hpp"

namespace cvap::test {

FakeMemory::FakeMemory() { memory::set_source(this); }
FakeMemory::~FakeMemory() { memory::set_source(nullptr); }

memory::Address FakeMemory::allocate(std::size_t size) {
  const memory::Address at = next_;
  regions_.emplace(at, std::vector<std::byte>(size));
  next_ += (size + 0x100) & ~std::size_t{0xF};  // a gap: a read past the end finds nothing
  return at;
}

std::span<const std::byte> FakeMemory::view(memory::Address address, std::size_t size) const {
  auto region = regions_.upper_bound(address);
  if (region == regions_.begin()) return {};
  region = std::prev(region);
  const memory::Address offset = address - region->first;
  if (offset + size > region->second.size()) return {};
  return std::span(region->second).subspan(offset, size);
}

std::span<std::byte> FakeMemory::bytes(memory::Address address, std::size_t size) {
  const std::span<const std::byte> found = view(address, size);
  if (found.size() != size) throw std::out_of_range("fake memory: a write outside every region");
  auto region = std::prev(regions_.upper_bound(address));
  return std::span(region->second).subspan(address - region->first, size);
}

void FakeMemory::write_bytes(memory::Address address, std::span<const std::byte> data) {
  const std::span<std::byte> to = bytes(address, data.size());
  std::ranges::copy(data, to.begin());
}

void FakeMemory::write_string(memory::Address address, std::string_view text) {
  for (std::size_t i = 0; i < text.size(); ++i) write(address + i, text[i]);
  write(address + text.size(), '\0');
}

void FakeMemory::write_u16string(memory::Address address, std::u16string_view text) {
  for (std::size_t i = 0; i < text.size(); ++i) write(address + (2 * i), text[i]);
  write(address + (2 * text.size()), u'\0');
}

}  // namespace cvap::test
