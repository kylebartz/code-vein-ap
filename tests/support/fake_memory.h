// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Fake game memory for the unit tests: regions at made-up addresses, read through base/memory as
// the game's would be (memory::SetSource).
#ifndef TESTS_SUPPORT_FAKE_MEMORY_H_
#define TESTS_SUPPORT_FAKE_MEMORY_H_

#include <cstddef>
#include <cstring>
#include <map>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

#include "base/memory.h"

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
  memory::Address Allocate(std::size_t size);

  // Writes `value`, `data` or `text` at `address`, which must be allocated.
  template <typename T>
    requires std::is_trivially_copyable_v<T>
  void Write(memory::Address address, const T& value) {
    std::memcpy(Bytes(address, sizeof(T)).data(), &value, sizeof(T));
  }
  void WriteBytes(memory::Address address, std::span<const std::byte> data);
  // NUL-terminated.
  void WriteString(memory::Address address, std::string_view text);
  void WriteU16string(memory::Address address, std::u16string_view text);

  // memory::Source: the `size` bytes at `address`, empty unless one region holds them all.
  [[nodiscard]] std::span<const std::byte> View(memory::Address address,
                                                std::size_t size) const override;

 private:
  // The writable bytes at address (they must be in one region).
  std::span<std::byte> Bytes(memory::Address address, std::size_t size);

  std::map<memory::Address, std::vector<std::byte>> regions_;  // by start
  memory::Address next_ = 0x10000;
};

}  // namespace cvap::test

#endif  // TESTS_SUPPORT_FAKE_MEMORY_H_
