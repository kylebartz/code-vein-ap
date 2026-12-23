// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "build/scan.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "doctest/doctest.h"

#include "base/memory.h"
#include "support/fake_memory.h"

namespace cvap {

namespace {

// `code` as the image's one executable section, in fake memory.
build::Image ImageOf(test::FakeMemory& fake, std::span<const uint8_t> code) {
  const memory::Address at = fake.Allocate(code.size());
  fake.WriteBytes(at, std::as_bytes(code));
  return {.base = at,
          .size = static_cast<uint32_t>(code.size()),
          .code = {{.start = at, .size = code.size()}}};
}

}  // namespace

TEST_CASE("patterns are hex bytes and ?? wildcards") {
  build::Pattern pattern;
  REQUIRE(pattern.Parse("48 8B 05 ?? ?? ?? ??"));
  CHECK_EQ(pattern.bytes, std::vector<uint8_t>{0x48, 0x8B, 0x05, 0, 0, 0, 0});
  CHECK_EQ(pattern.any, std::vector<bool>{false, false, false, true, true, true, true});
  CHECK(pattern.Parse("e8"));
}

TEST_CASE("malformed patterns are refused") {
  build::Pattern pattern;
  CHECK_FALSE(pattern.Parse(""));
  CHECK_FALSE(pattern.Parse("4"));      // half a byte
  CHECK_FALSE(pattern.Parse("48 4G"));  // not hex
  CHECK_FALSE(pattern.Parse("?? 48"));  // starts with a wildcard: nothing to search for
}

TEST_CASE("a scan finds every match in the code, at most the limit") {
  test::FakeMemory fake;
  constexpr std::array<uint8_t, 12> kCode = {0x90, 0x48, 0x8B, 0x05, 0x11, 0x22,
                                             0x48, 0x8B, 0x0D, 0x48, 0x8B, 0x05};
  const build::Image image = ImageOf(fake, kCode);

  build::Pattern pattern;
  REQUIRE(pattern.Parse("48 8B 05"));
  CHECK_EQ(build::Scan(image, pattern),
           std::vector<memory::Address>{image.base + 1, image.base + 9});
  CHECK_EQ(build::Scan(image, pattern, 1), std::vector<memory::Address>{image.base + 1});

  REQUIRE(pattern.Parse("48 8B ?? 11"));
  CHECK_EQ(build::Scan(image, pattern), std::vector<memory::Address>{image.base + 1});

  REQUIRE(pattern.Parse("8B 05 11 22 33"));
  CHECK(build::Scan(image, pattern).empty());
}

TEST_CASE("a match that would run past the section's end isn't one") {
  test::FakeMemory fake;
  constexpr std::array<uint8_t, 4> kCode = {0x00, 0x00, 0x48, 0x8B};
  build::Pattern pattern;
  REQUIRE(pattern.Parse("48 8B 05"));
  CHECK(build::Scan(ImageOf(fake, kCode), pattern).empty());
}

TEST_CASE("rip-relative targets are from the instruction's end") {
  test::FakeMemory fake;
  // mov rax, [rip + 0x10] and lea rcx, [rip - 0x20]: 7 bytes each, the disp32 at 3.
  constexpr std::array<uint8_t, 14> kCode = {0x48, 0x8B, 0x05, 0x10, 0x00, 0x00, 0x00,
                                             0x48, 0x8D, 0x0D, 0xE0, 0xFF, 0xFF, 0xFF};
  const memory::Address at = ImageOf(fake, kCode).base;

  CHECK_EQ(build::RipTarget(at, 3, 7), at + 7 + 0x10);
  CHECK_EQ(build::RipTarget(at + 7, 3, 7), at + 14 - 0x20);
}

TEST_CASE("a jmp stub is followed once; anything else is the function itself") {
  test::FakeMemory fake;
  // jmp +0x100, then a jmp back 5 bytes to itself's start, then a ret.
  constexpr std::array<uint8_t, 11> kCode = {0xE9, 0x00, 0x01, 0x00, 0x00, 0xE9,
                                             0xF6, 0xFF, 0xFF, 0xFF, 0xC3};
  const memory::Address at = ImageOf(fake, kCode).base;

  CHECK_EQ(build::FollowJmp(at), at + 5 + 0x100);
  CHECK_EQ(build::FollowJmp(at + 5), at);
  CHECK_EQ(build::FollowJmp(at + 10), at + 10);
}

}  // namespace cvap
