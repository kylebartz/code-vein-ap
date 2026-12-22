#include "build/scan.hpp"

#include <windows.h>

#include <cstdlib>
#include <cstring>

namespace cvap::build {

Image Image::main_module() {
  Image image;
  auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(GetModuleHandleW(nullptr));
  image.base = reinterpret_cast<std::uintptr_t>(dos);
  auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image.base + dos->e_lfanew);
  image.size = nt->OptionalHeader.SizeOfImage;
  const IMAGE_SECTION_HEADER* section = IMAGE_FIRST_SECTION(nt);
  for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
    if (section->Characteristics & IMAGE_SCN_MEM_EXECUTE) {
      image.code.push_back({image.base + section->VirtualAddress, section->Misc.VirtualSize});
    }
  }
  return image;
}

bool Pattern::parse(const char* text) {
  bytes.clear();
  any.clear();
  for (const char* p = text; *p;) {
    if (*p == ' ') {
      ++p;
    } else if (p[0] == '?' && p[1] == '?') {
      bytes.push_back(0);
      any.push_back(true);
      p += 2;
    } else {
      char* end = nullptr;
      const char digits[3] = {p[0], p[0] ? p[1] : '\0', '\0'};
      unsigned long value = std::strtoul(digits, &end, 16);
      if (end != digits + 2) return false;
      bytes.push_back(static_cast<std::uint8_t>(value));
      any.push_back(false);
      p += 2;
    }
  }
  return !bytes.empty() && !any.front();
}

std::vector<std::uintptr_t> scan(const Image& image, const Pattern& pattern, std::size_t limit) {
  std::vector<std::uintptr_t> hits;
  const std::size_t n = pattern.bytes.size();
  for (const Image::Section& section : image.code) {
    if (section.size < n) continue;
    auto* data = reinterpret_cast<const std::uint8_t*>(section.start);
    const std::uint8_t* last = data + section.size - n;
    // The first byte is never a wildcard (parse), so memchr finds the candidates.
    for (const std::uint8_t* p = data; p <= last; ++p) {
      p = static_cast<const std::uint8_t*>(std::memchr(p, pattern.bytes[0], last - p + 1));
      if (!p) break;
      std::size_t i = 1;
      while (i < n && (pattern.any[i] || p[i] == pattern.bytes[i])) ++i;
      if (i == n) {
        hits.push_back(reinterpret_cast<std::uintptr_t>(p));
        if (hits.size() >= limit) return hits;
      }
    }
  }
  return hits;
}

std::uintptr_t follow_jmp(std::uintptr_t address) {
  auto* p = reinterpret_cast<const std::uint8_t*>(address);
  return p[0] == 0xE9 ? rip_target(address, 1, 5) : address;
}

}  // namespace cvap::build
