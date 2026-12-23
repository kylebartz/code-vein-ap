#include "build/scan.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string_view>
#include <vector>

#include "base/memory.hpp"

namespace cvap::build {

using memory::Address;

bool Pattern::parse(const char* text) {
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
      char* end = nullptr;  // NOLINT(misc-const-correctness) -- strtoul's out-parameter is char**
      const std::array<char, 3> digits = {rest[i], i + 1 < rest.size() ? rest[i + 1] : '\0', '\0'};
      const unsigned long value = std::strtoul(digits.data(), &end, 16);
      if (end != &digits[2]) return false;
      bytes.push_back(static_cast<std::uint8_t>(value));
      any.push_back(false);
      i += 2;
    }
  }
  return !bytes.empty() && !any.front();
}

namespace {

bool matches_at(std::span<const std::byte> data, std::size_t at, const Pattern& pattern) {
  for (std::size_t i = 1; i < pattern.bytes.size(); ++i) {
    if (!pattern.any[i] && data[at + i] != std::byte{pattern.bytes[i]}) return false;
  }
  return true;
}

}  // namespace

std::vector<Address> scan(const Image& image, const Pattern& pattern, std::size_t limit) {
  std::vector<Address> hits;
  const std::size_t n = pattern.bytes.size();
  const std::byte first{pattern.bytes[0]};  // never a wildcard (parse): find the candidates

  for (const Image::Section& section : image.code) {
    if (section.size < n) continue;
    const std::span<const std::byte> data = memory::view(section.start, section.size);
    const auto candidates = data.first(data.size() - n + 1);
    for (auto it = std::ranges::find(candidates, first); it != candidates.end();
         it = std::find(it + 1, candidates.end(), first)) {
      const auto at = static_cast<std::size_t>(it - candidates.begin());
      if (!matches_at(data, at, pattern)) continue;
      hits.push_back(section.start + at);
      if (hits.size() >= limit) return hits;
    }
  }
  return hits;
}

Address rip_target(Address insn, int disp_at, int length) {
  const auto disp = memory::read<std::int32_t>(insn + static_cast<Address>(disp_at));
  return insn + static_cast<Address>(length) +
         static_cast<Address>(static_cast<std::intptr_t>(disp));
}

Address follow_jmp(Address address) {
  return memory::read<std::uint8_t>(address) == 0xE9 ? rip_target(address, 1, 5) : address;
}

}  // namespace cvap::build
