// Byte-signature scanning over the game's main module (research/engine.md).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace cvap::build {

// The game's image as loaded: its base and executable sections.
struct Image {
  std::uintptr_t base = 0;
  std::uint32_t size = 0;
  struct Section {
    std::uintptr_t start;
    std::size_t size;
  };
  std::vector<Section> code;

  static Image main_module();
};

// "48 8B 05 ?? ?? ?? ??": hex bytes, "??" for any byte. Returns false for a malformed pattern.
struct Pattern {
  std::vector<std::uint8_t> bytes;
  std::vector<bool> any;
  bool parse(const char* text);
};

// Every address in the image's executable sections where the pattern matches (at most `limit`).
std::vector<std::uintptr_t> scan(const Image& image, const Pattern& pattern, std::size_t limit = 8);

// The target of a rip-relative operand: the instruction at `insn`, its disp32 at `disp_at`
// bytes in, `length` bytes long.
inline std::uintptr_t rip_target(std::uintptr_t insn, int disp_at, int length) {
  std::int32_t disp;
  std::memcpy(&disp, reinterpret_cast<const void*>(insn + disp_at), sizeof disp);
  return insn + length + disp;
}

// Follows a 5-byte `jmp rel32` (the stubs Denuvo leaves at original function addresses) once.
std::uintptr_t follow_jmp(std::uintptr_t address);

}  // namespace cvap::build
