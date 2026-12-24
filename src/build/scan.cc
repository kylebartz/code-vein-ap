// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "build/scan.h"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <system_error>
#include <vector>

#include "base/error.h"
#include "base/memory.h"

namespace cvap::build {

using memory::Address;

bool Pattern::Parse(const char* text) {
  bytes.clear();
  any.clear();

  const std::string_view rest(text);
  for (std::size_t i = 0; i < rest.size();) {
    if (rest[i] == ' ') {
      ++i;
    } else if (rest.substr(i, 2) == "??") {
      bytes.push_back(0);
      any.push_back(true);
      i += 2;
    } else {
      const std::string_view digits = rest.substr(i, 2);
      const char* last = std::to_address(digits.end());
      uint8_t value = 0;
      const auto [end, error] = std::from_chars(std::to_address(digits.begin()), last, value, 16);
      if (error != std::errc() || digits.size() != 2 || end != last) return false;
      bytes.push_back(value);
      any.push_back(false);
      i += 2;
    }
  }
  return !bytes.empty() && !any.front();
}

namespace {

bool MatchesAt(std::span<const std::byte> data, std::size_t at, const Pattern& pattern) {
  for (std::size_t i = 1; i < pattern.bytes.size(); ++i) {
    if (!pattern.any[i] && data[at + i] != std::byte{pattern.bytes[i]}) return false;
  }
  return true;
}

}  // namespace

std::vector<Address> Scan(const Image& image, const Pattern& pattern, std::size_t limit) {
  std::vector<Address> hits;
  const std::size_t n = pattern.bytes.size();
  const std::byte first{pattern.bytes[0]};  // never a wildcard (parse): find the candidates

  for (const Image::Section& section : image.code) {
    if (section.size < n) continue;
    const std::span<const std::byte> data = memory::View(section.start, section.size);
    const auto candidates = data.first(data.size() - n + 1);
    for (auto it = std::ranges::find(candidates, first); it != candidates.end();
         it = std::find(it + 1, candidates.end(), first)) {
      const auto at = static_cast<std::size_t>(it - candidates.begin());
      if (!MatchesAt(data, at, pattern)) continue;
      hits.push_back(section.start + at);
      if (hits.size() >= limit) return hits;
    }
  }
  return hits;
}

Address RipTarget(Address insn, int disp_at, int length) {
  const auto disp = memory::Read<int32_t>(insn + static_cast<Address>(disp_at));
  return insn + static_cast<Address>(length) + static_cast<Address>(static_cast<intptr_t>(disp));
}

Address FollowJmp(Address address) {
  return memory::Read<uint8_t>(address) == 0xE9 ? RipTarget(address, 1, 5) : address;
}

Address Resolved(Address match, int offset, Resolve resolve) {
  const Address at = match + static_cast<Address>(offset);
  return resolve == Resolve::kRip32 ? RipTarget(at, 0, 4) : at;
}

std::optional<int32_t> VirtualCallOffset(Address insn) {
  // A REX prefix (0x40 to 0x4F) may come first: `jmp` has REX.W (48 FF A0) in the thunks.
  Address at = insn;
  const std::optional<uint8_t> first = memory::TryRead<uint8_t>(at);
  if (first && (*first & 0xF0) == 0x40) ++at;
  const std::optional<uint8_t> opcode = memory::TryRead<uint8_t>(at);
  const std::optional<uint8_t> modrm = memory::TryRead<uint8_t>(at + 1);
  if (opcode != 0xFF || !modrm) return std::nullopt;

  // ModRM: mod in bits 7-6, the operation in 5-3 (2 call, 4 jmp), the base register in 2-0. mod 01
  // is [reg+disp8], 10 [reg+disp32]; base 100 would need a SIB byte, which no thunk has.
  const auto mod = static_cast<uint8_t>(*modrm >> 6);
  const auto operation = static_cast<uint8_t>((*modrm >> 3) & 7);
  const auto base = static_cast<uint8_t>(*modrm & 7);
  if ((operation != 2 && operation != 4) || base == 4) return std::nullopt;
  if (mod == 1) {
    const std::optional<int8_t> disp = memory::TryRead<int8_t>(at + 2);
    return disp ? std::optional<int32_t>(*disp) : std::nullopt;
  }
  if (mod == 2) return memory::TryRead<int32_t>(at + 2);
  return std::nullopt;
}

namespace {

// The entry of `vtable` that the virtual call at `insn` reads.
Result<Address> VtableEntry(Address thunk, Address insn, Address vtable) {
  const std::optional<int32_t> disp = VirtualCallOffset(insn);
  if (!disp) {
    return Fail(
        std::format("the thunk at {:016X} has no virtual call at +{:#x}", thunk, insn - thunk));
  }
  if (vtable == 0) {
    return Fail(
        std::format("the virtual call at +{:#x} of the thunk at {:016X} needs its "
                    "class's vtable",
                    insn - thunk, thunk));
  }
  const Address slot = vtable + static_cast<Address>(static_cast<intptr_t>(*disp));
  const std::optional<Address> entry = memory::TryRead<Address>(slot);
  if (!entry) {
    return Fail(std::format("the vtable at {:016X} can't be read at {:+#x}", vtable, *disp));
  }
  return *entry;
}

}  // namespace

Result<Address> FindInThunk(Address thunk, std::size_t within, const Pattern& pattern, int offset,
                            Resolve resolve, Address vtable) {
  if (memory::CheckedView(thunk, within).empty()) {
    return Fail(std::format("the thunk at {:016X} can't be read", thunk));
  }
  const Image window{.base = thunk, .size = 0, .code = {{.start = thunk, .size = within}}};
  const std::vector<Address> hits = Scan(window, pattern, 2);
  if (hits.size() != 1) {
    return Fail(std::format("the thunk at {:016X} has {} in its first {:#x} bytes", thunk,
                            hits.empty() ? "no match" : "more than one match", within));
  }

  Address address = 0;
  if (resolve == Resolve::kVtable) {
    const Result<Address> entry =
        VtableEntry(thunk, hits[0] + static_cast<Address>(offset), vtable);
    if (!entry) return entry;
    address = *entry;
  } else {
    address = Resolved(hits[0], offset, resolve);
  }
  for (int i = 0; i < 3 && memory::TryRead<uint8_t>(address) == 0xE9; ++i) {
    address = FollowJmp(address);
  }
  return address;
}

}  // namespace cvap::build
