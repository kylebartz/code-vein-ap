// Fake game memory for the unit tests: regions at made-up addresses, read through base/memory as
// the game's would be (memory::set_source).
#pragma once

#include <cstddef>
#include <cstring>
#include <map>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

#include "base/memory.hpp"

namespace cvap::test {

class FakeMemory final : public memory::Source {
 public:
  // Puts itself in place of the process's memory until it goes.
  FakeMemory();
  FakeMemory(const FakeMemory&) = delete;
  FakeMemory& operator=(const FakeMemory&) = delete;
  FakeMemory(FakeMemory&&) = delete;
  FakeMemory& operator=(FakeMemory&&) = delete;
  ~FakeMemory() override;

  // `size` zero bytes at a new address (16-aligned, never 0), which it returns.
  memory::Address allocate(std::size_t size);

  template <typename T>
    requires std::is_trivially_copyable_v<T>
  void write(memory::Address address, const T& value) {
    std::memcpy(bytes(address, sizeof(T)).data(), &value, sizeof(T));
  }
  void write_bytes(memory::Address address, std::span<const std::byte> data);
  // NUL-terminated.
  void write_string(memory::Address address, std::string_view text);
  void write_u16string(memory::Address address, std::u16string_view text);

  [[nodiscard]] std::span<const std::byte> view(memory::Address address,
                                                std::size_t size) const override;

 private:
  // The writable bytes at address (they must be in one region).
  std::span<std::byte> bytes(memory::Address address, std::size_t size);

  std::map<memory::Address, std::vector<std::byte>> regions_;  // by start
  memory::Address next_ = 0x10000;
};

}  // namespace cvap::test
