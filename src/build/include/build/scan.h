// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Byte-signature scanning over the game's main module (research/engine.md).
#ifndef SRC_BUILD_INCLUDE_BUILD_SCAN_H_
#define SRC_BUILD_INCLUDE_BUILD_SCAN_H_

#include <cstddef>
#include <cstdint>
#include <vector>

#include "base/error.h"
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

// How a signature's match leads to the address it is for (signatures.inc): match + offset, or the
// target of the rel32 there, read as the last field of its instruction.
enum class Resolve : uint8_t { kNone, kRip32 };
[[nodiscard]] memory::Address Resolved(memory::Address match, int offset, Resolve resolve);

// A native function's implementation, from its exec thunk (research/engine.md, "Hooking a native
// function"): the one place in the `within` bytes from `thunk` where `pattern` matches, resolved,
// then the jmp stubs it leads to followed (at most three). Fails if the bytes can't be read or the
// pattern matches none or more than once there.
[[nodiscard]] Result<memory::Address> FindInThunk(memory::Address thunk, std::size_t within,
                                                  const Pattern& pattern, int offset,
                                                  Resolve resolve);

}  // namespace cvap::build

#endif  // SRC_BUILD_INCLUDE_BUILD_SCAN_H_
