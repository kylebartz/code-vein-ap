// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "base/memory.h"

#ifdef _WIN32
#include <windows.h>
#endif
#if defined(_MSC_VER) && !defined(__clang__)
#include <xmmintrin.h>
#endif

#include <cstddef>
#include <optional>
#include <span>
#include <string>

namespace cvap::memory {

namespace {

const Source* fake = nullptr;  // the test's memory, or nullptr for the process

bool ReadableInProcess(Address address, std::size_t size) {
#ifdef _WIN32
  if (address == 0) return false;
  MEMORY_BASIC_INFORMATION info;
  if (VirtualQuery(Pointer(address), &info, sizeof info) == 0) return false;

  constexpr DWORD kReadable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                              PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
  const Address end = memory::AddressOf(info.BaseAddress) + info.RegionSize;
  return info.State == MEM_COMMIT && (info.Protect & kReadable) != 0 &&
         (info.Protect & PAGE_GUARD) == 0 && address + size <= end;
#else
  // Only the fake memory of the native tests is checked.
  (void)address;
  (void)size;
  return false;
#endif
}

template <typename Char>
std::basic_string<Char> ReadText(Address address) {
  if (!fake) return std::basic_string<Char>(Pointer<const Char>(address));

  std::basic_string<Char> out;
  for (;; address += sizeof(Char)) {
    const auto c = Read<Char>(address);
    if (c == Char{}) return out;
    out += c;
  }
}

}  // namespace

void SetSource(const Source* source) { fake = source; }

void Prefetch(Address address) {
  if (fake != nullptr) return;
#if defined(_MSC_VER) && !defined(__clang__)
  _mm_prefetch(static_cast<const char*>(Pointer(address)), _MM_HINT_T0);
#else
  __builtin_prefetch(Pointer(address));
#endif
}

std::span<const std::byte> View(Address address, std::size_t size) {
  if (fake != nullptr) return fake->View(address, size);
  return {Pointer<const std::byte>(address), size};
}

std::span<const std::byte> CheckedView(Address address, std::size_t size) {
  if (fake != nullptr) return fake->View(address, size);
  if (!ReadableInProcess(address, size)) return {};
  return View(address, size);
}

std::string ReadString(Address address) { return ReadText<char>(address); }
std::u16string ReadU16string(Address address) { return ReadText<char16_t>(address); }

std::optional<std::string> TryReadString(Address address, std::size_t max_length) {
  std::string out;
  for (std::size_t i = 0; i < max_length; ++i) {
    const std::optional<char> c = TryRead<char>(address + i);
    if (!c) return std::nullopt;
    if (*c == '\0') break;
    out += *c;
  }
  return out;
}

void* Pointer(Address address) {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr) -- memory
  return reinterpret_cast<void*>(address);
}

Address AddressOf(const void* pointer) {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- the memory boundary
  return reinterpret_cast<Address>(pointer);
}

}  // namespace cvap::memory
