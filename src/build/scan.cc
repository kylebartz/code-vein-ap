// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "build/scan.h"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <span>
#include <string_view>
#include <system_error>
#include <vector>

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

}  // namespace cvap::build
