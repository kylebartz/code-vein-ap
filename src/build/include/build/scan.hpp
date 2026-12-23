// Byte-signature scanning over the game's main module (research/engine.md).
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "base/memory.hpp"

namespace cvap::build {

// An image as loaded: its base and executable sections.
struct Image {
  memory::Address base = 0;
  std::uint32_t size = 0;
  struct Section {
    memory::Address start;
    std::size_t size;
  };
  std::vector<Section> code;
};

// "48 8B 05 ?? ?? ?? ??": hex bytes, "??" for any byte. Returns false for a malformed pattern.
struct Pattern {
  std::vector<std::uint8_t> bytes;
  std::vector<bool> any;
  [[nodiscard]] bool parse(const char* text);
};

// Every address in the image's executable sections where the pattern matches (at most `limit`).
[[nodiscard]] std::vector<memory::Address> scan(const Image& image, const Pattern& pattern,
                                                std::size_t limit = 8);

// The target of a rip-relative operand: the instruction at `insn`, its disp32 at `disp_at`
// bytes in, `length` bytes long.
[[nodiscard]] memory::Address rip_target(memory::Address insn, int disp_at, int length);

// Follows a 5-byte `jmp rel32` (the stubs Denuvo leaves at original function addresses) once.
[[nodiscard]] memory::Address follow_jmp(memory::Address address);

}  // namespace cvap::build
