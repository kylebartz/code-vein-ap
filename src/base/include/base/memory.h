// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Game memory (docs/standards/game-memory.md): every read of memory the game owns, and every cast
// between an address and a pointer, goes through here.
//
// Reads come from the process (the game's memory), or from fake memory a test puts in place
// (SetSource). A trusted read is a plain read: for memory the caller knows is there, such as a
// live object's fields on the game thread; a wrong address crashes, as it would without this
// module. A guarded read checks the memory first and can fail: for addresses that may be stale
// or unmapped (a check against the live engine, a stack walk).
#ifndef SRC_BASE_INCLUDE_BASE_MEMORY_H_
#define SRC_BASE_INCLUDE_BASE_MEMORY_H_

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <type_traits>

namespace cvap::memory {

using Address = uintptr_t;

// Where reads come from when it isn't the process: a test's fake memory.
class Source {
 public:
  Source() = default;
  Source(const Source&) = delete;
  Source& operator=(const Source&) = delete;
  Source(Source&&) = delete;
  Source& operator=(Source&&) = delete;
  virtual ~Source() = default;

  // The `size` bytes at `address`, or an empty span unless all of them are there.
  [[nodiscard]] virtual std::span<const std::byte> View(Address address,
                                                        std::size_t size) const = 0;
};

// Reads go to `source` from now on; nullptr for the process again. For tests: set it before
// anything reads, from the thread that reads.
void SetSource(const Source* source);

// The `size` bytes at `address`, read in place. Trusted; from fake memory, empty if absent.
[[nodiscard]] std::span<const std::byte> View(Address address, std::size_t size);

// Guarded: empty unless all `size` bytes are readable (committed, readable, not a guard page).
[[nodiscard]] std::span<const std::byte> CheckedView(Address address, std::size_t size);

template <typename T>
concept Readable = std::is_trivially_copyable_v<T> && std::is_default_constructible_v<T>;

// A T at `address`. Trusted: from fake memory that lacks it, a value-initialized T.
template <Readable T>
[[nodiscard]] T Read(Address address) {
  T value{};
  const std::span<const std::byte> bytes = View(address, sizeof(T));
  if (bytes.size() == sizeof(T)) std::memcpy(&value, bytes.data(), sizeof(T));
  return value;
}

// A T at `address`, or nothing if it can't be read. Guarded.
template <Readable T>
[[nodiscard]] std::optional<T> TryRead(Address address) {
  const std::span<const std::byte> bytes = CheckedView(address, sizeof(T));
  if (bytes.size() != sizeof(T)) return std::nullopt;
  T value{};
  std::memcpy(&value, bytes.data(), sizeof(T));
  return value;
}

// The NUL-terminated text at `address`. Trusted.
[[nodiscard]] std::string ReadString(Address address);
[[nodiscard]] std::u16string ReadU16string(Address address);

// The NUL-terminated text at `address`, at most `max_length` characters (cut there), or nothing if
// a character can't be read. Guarded.
[[nodiscard]] std::optional<std::string> TryReadString(Address address, std::size_t max_length);

// Asks the processor to start loading the cache line at `address`, so that a read of it soon after
// doesn't wait: for a walk that reads objects scattered in memory (ue::ForEachObject). A hint,
// not a read: it never faults, whatever the address, and does nothing for fake memory.
void Prefetch(Address address);

// An address as the pointer Win32, the host or a log line wants, and back.
[[nodiscard]] void* Pointer(Address address);
template <typename T>
[[nodiscard]] T* Pointer(Address address) {
  return static_cast<T*>(Pointer(address));
}
[[nodiscard]] Address AddressOf(const void* pointer);

// The function at `address`, to call it.
template <typename Fn>
  requires std::is_pointer_v<Fn> && std::is_function_v<std::remove_pointer_t<Fn>>
[[nodiscard]] Fn Function(Address address) {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr) -- memory
  return reinterpret_cast<Fn>(address);
}

}  // namespace cvap::memory

#endif  // SRC_BASE_INCLUDE_BASE_MEMORY_H_
