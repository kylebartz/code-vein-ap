// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Byte-signature scanning over the game's main module (research/engine.md).
#ifndef SRC_BUILD_INCLUDE_BUILD_SCAN_H_
#define SRC_BUILD_INCLUDE_BUILD_SCAN_H_

#include <cstddef>
#include <cstdint>
#include <vector>

#include "base/memory.h"

namespace cvap::build {

// An image as loaded: its base and executable sections.
struct Image {
  memory::Address base = 0;
  uint32_t size = 0;
  struct Section {
    memory::Address start;
    std::size_t size;
  };
  std::vector<Section> code;
};

// "48 8B 05 ?? ?? ?? ??": hex bytes, "??" for any byte. Returns false for a malformed pattern.
struct Pattern {
  std::vector<uint8_t> bytes;
  std::vector<bool> any;
  // Reads `text` into bytes and any: false if it is malformed or starts with "??".
  [[nodiscard]] bool Parse(const char* text);
};

// Every address in the image's executable sections where the pattern matches (at most `limit`).
[[nodiscard]] std::vector<memory::Address> Scan(const Image& image, const Pattern& pattern,
                                                std::size_t limit = 8);

// The target of a rip-relative operand: the instruction at `insn`, its disp32 at `disp_at`
// bytes in, `length` bytes long.
[[nodiscard]] memory::Address RipTarget(memory::Address insn, int disp_at, int length);

// Follows a 5-byte `jmp rel32` (the stubs Denuvo leaves at original function addresses) once.
[[nodiscard]] memory::Address FollowJmp(memory::Address address);

}  // namespace cvap::build

#endif  // SRC_BUILD_INCLUDE_BUILD_SCAN_H_
