#include "build/scan.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <doctest/doctest.h>

#include "base/memory.hpp"
#include "support/fake_memory.hpp"

namespace cvap {

namespace {

// `code` as the image's one executable section, in fake memory.
build::Image image_of(test::FakeMemory& fake, std::span<const std::uint8_t> code) {
  const memory::Address at = fake.allocate(code.size());
  fake.write_bytes(at, std::as_bytes(code));
  return {.base = at,
          .size = static_cast<std::uint32_t>(code.size()),
          .code = {{.start = at, .size = code.size()}}};
}

}  // namespace

TEST_CASE("patterns are hex bytes and ?? wildcards") {
  build::Pattern pattern;
  REQUIRE(pattern.parse("48 8B 05 ?? ?? ?? ??"));
  CHECK(pattern.bytes == std::vector<std::uint8_t>{0x48, 0x8B, 0x05, 0, 0, 0, 0});
  CHECK(pattern.any == std::vector<bool>{false, false, false, true, true, true, true});
  CHECK(pattern.parse("e8"));
}

TEST_CASE("malformed patterns are refused") {
  build::Pattern pattern;
  CHECK_FALSE(pattern.parse(""));
  CHECK_FALSE(pattern.parse("4"));      // half a byte
  CHECK_FALSE(pattern.parse("48 4G"));  // not hex
  CHECK_FALSE(pattern.parse("?? 48"));  // starts with a wildcard: nothing to search for
}

TEST_CASE("a scan finds every match in the code, at most the limit") {
  test::FakeMemory fake;
  constexpr std::array<std::uint8_t, 12> kCode = {0x90, 0x48, 0x8B, 0x05, 0x11, 0x22,
                                                  0x48, 0x8B, 0x0D, 0x48, 0x8B, 0x05};
  const build::Image image = image_of(fake, kCode);

  build::Pattern pattern;
  REQUIRE(pattern.parse("48 8B 05"));
  CHECK(build::scan(image, pattern) ==
        std::vector<memory::Address>{image.base + 1, image.base + 9});
  CHECK(build::scan(image, pattern, 1) == std::vector<memory::Address>{image.base + 1});

  REQUIRE(pattern.parse("48 8B ?? 11"));
  CHECK(build::scan(image, pattern) == std::vector<memory::Address>{image.base + 1});

  REQUIRE(pattern.parse("8B 05 11 22 33"));
  CHECK(build::scan(image, pattern).empty());
}

TEST_CASE("a match that would run past the section's end isn't one") {
  test::FakeMemory fake;
  constexpr std::array<std::uint8_t, 4> kCode = {0x00, 0x00, 0x48, 0x8B};
  build::Pattern pattern;
  REQUIRE(pattern.parse("48 8B 05"));
  CHECK(build::scan(image_of(fake, kCode), pattern).empty());
}

TEST_CASE("rip-relative targets are from the instruction's end") {
  test::FakeMemory fake;
  // mov rax, [rip + 0x10] and lea rcx, [rip - 0x20]: 7 bytes each, the disp32 at 3.
  constexpr std::array<std::uint8_t, 14> kCode = {0x48, 0x8B, 0x05, 0x10, 0x00, 0x00, 0x00,
                                                  0x48, 0x8D, 0x0D, 0xE0, 0xFF, 0xFF, 0xFF};
  const memory::Address at = image_of(fake, kCode).base;

  CHECK(build::rip_target(at, 3, 7) == at + 7 + 0x10);
  CHECK(build::rip_target(at + 7, 3, 7) == at + 14 - 0x20);
}

TEST_CASE("a jmp stub is followed once; anything else is the function itself") {
  test::FakeMemory fake;
  // jmp +0x100, then a jmp back 5 bytes to itself's start, then a ret.
  constexpr std::array<std::uint8_t, 11> kCode = {0xE9, 0x00, 0x01, 0x00, 0x00, 0xE9,
                                                  0xF6, 0xFF, 0xFF, 0xFF, 0xC3};
  const memory::Address at = image_of(fake, kCode).base;

  CHECK(build::follow_jmp(at) == at + 5 + 0x100);
  CHECK(build::follow_jmp(at + 5) == at);
  CHECK(build::follow_jmp(at + 10) == at + 10);
}

}  // namespace cvap
