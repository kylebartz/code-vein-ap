// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "build/scan.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <vector>

#include "doctest/doctest.h"

#include "base/error.h"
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

namespace {

// A thunk as research/engine.md's IsDying one is laid out, in fake memory: filler, then at
// `call_at` a `call rel32` (E8) to a jmp stub 0x200 bytes on, which jumps to the implementation
// 0x100 bytes after it; the same call again at `again_at`, if not 0, to another place.
struct Thunk {
  test::FakeMemory fake;
  memory::Address thunk = fake.Allocate(0x400);
  memory::Address stub = thunk + 0x200;
  memory::Address implementation = stub + 5 + 0x100;

  explicit Thunk(std::size_t call_at, std::size_t again_at = 0) {
    for (std::size_t i = 0; i < 0x200; ++i) fake.Write<uint8_t>(thunk + i, 0x90);
    Call(call_at, stub);
    if (again_at != 0) Call(again_at, thunk + 0x380);
    fake.Write<uint8_t>(stub, 0xE9);
    fake.Write<int32_t>(stub + 1, 0x100);
    fake.Write<uint8_t>(implementation, 0xC3);
  }

  // `48 89 7B 20 E8 <rel32>` at thunk + at: mov [rbx+0x20], rdi, then the call.
  void Call(std::size_t at, memory::Address to) {
    const memory::Address insn = thunk + at;
    constexpr std::array<uint8_t, 4> kMov = {0x48, 0x89, 0x7B, 0x20};
    fake.WriteBytes(insn, std::as_bytes(std::span(kMov)));
    fake.Write<uint8_t>(insn + 4, 0xE8);
    fake.Write<int32_t>(insn + 5, static_cast<int32_t>(to - (insn + 9)));
  }
};

build::Pattern CallPattern() {
  build::Pattern pattern;
  REQUIRE(pattern.Parse("48 89 7B 20 E8 ?? ?? ?? ??"));
  return pattern;
}

}  // namespace

TEST_CASE("an implementation is the call in its thunk, past the jmp stub it leads to") {
  const Thunk t(0x55);
  const Result<memory::Address> found =
      build::FindInThunk(t.thunk, 0x100, CallPattern(), 5, build::Resolve::kRip32);
  CHECK_EQ(found, Result<memory::Address>(t.implementation));
  CHECK_EQ(build::Resolved(t.thunk + 0x55, 5, build::Resolve::kNone), t.thunk + 0x5A);
}

TEST_CASE("only the thunk's first bytes are searched, and they must match once") {
  // The next thunk's call, past `within`, is not this one's.
  const Thunk next(0x55, 0x155);
  CHECK_EQ(build::FindInThunk(next.thunk, 0x100, CallPattern(), 5, build::Resolve::kRip32),
           Result<memory::Address>(next.implementation));

  const Thunk twice(0x20, 0x60);
  const Result<memory::Address> ambiguous =
      build::FindInThunk(twice.thunk, 0x100, CallPattern(), 5, build::Resolve::kRip32);
  REQUIRE_FALSE(ambiguous);
  CHECK_EQ(ambiguous.error().message,
           std::format("the thunk at {:016X} has more than one match in its first 0x100 bytes",
                       twice.thunk));

  const Thunk late(0x120);
  const Result<memory::Address> none =
      build::FindInThunk(late.thunk, 0x100, CallPattern(), 5, build::Resolve::kRip32);
  REQUIRE_FALSE(none);
  CHECK_EQ(none.error().message,
           std::format("the thunk at {:016X} has no match in its first 0x100 bytes", late.thunk));

  const Result<memory::Address> unreadable =
      build::FindInThunk(late.thunk + 0x300, 0x200, CallPattern(), 5, build::Resolve::kRip32);
  REQUIRE_FALSE(unreadable);
  CHECK_EQ(unreadable.error().message,
           std::format("the thunk at {:016X} can't be read", late.thunk + 0x300));
}

namespace {

// The displacement of the virtual call in `bytes`, written to fake memory.
std::optional<int32_t> OffsetOf(std::span<const uint8_t> bytes) {
  test::FakeMemory fake;
  const memory::Address at = fake.Allocate(16);
  fake.WriteBytes(at, std::as_bytes(bytes));
  return build::VirtualCallOffset(at);
}

}  // namespace

TEST_CASE("a virtual call's displacement is read from its instruction") {
  // As the thunks have them (research/engine.md, "Hooking a member function"): RPCServer_GainItem's
  // call [rax+0x480], MulticastGainRewards's jmp [rax+0x5F0] (REX.W), FieldTriggerBase's
  // jmp [rax+8] (disp8).
  CHECK_EQ(OffsetOf(std::array<uint8_t, 6>{0xFF, 0x90, 0x80, 0x04, 0x00, 0x00}), 0x480);
  CHECK_EQ(OffsetOf(std::array<uint8_t, 7>{0x48, 0xFF, 0xA0, 0xF0, 0x05, 0x00, 0x00}), 0x5F0);
  CHECK_EQ(OffsetOf(std::array<uint8_t, 4>{0x48, 0xFF, 0x60, 0x08}), 8);
  CHECK_EQ(OffsetOf(std::array<uint8_t, 3>{0xFF, 0x51, 0xF8}), -8);  // call [rcx-8]

  // Not one: a direct call, no displacement, a SIB byte, another operation (push), not FF.
  CHECK_FALSE(OffsetOf(std::array<uint8_t, 5>{0xE8, 0x10, 0x00, 0x00, 0x00}));
  CHECK_FALSE(OffsetOf(std::array<uint8_t, 2>{0xFF, 0x10}));
  CHECK_FALSE(OffsetOf(std::array<uint8_t, 4>{0xFF, 0x54, 0x24, 0x08}));
  CHECK_FALSE(OffsetOf(std::array<uint8_t, 6>{0xFF, 0xB0, 0x80, 0x04, 0x00, 0x00}));
  CHECK_FALSE(OffsetOf(std::array<uint8_t, 3>{0x48, 0x8B, 0x06}));
}

namespace {

// A member function's thunk as RPCServer_GainItem's is laid out (research/engine.md, "Hooking a
// member function"): filler, then `mov rax, [rsi]; call [rax+0x478]` (_Validate) at +0x20 and
// `mov rax, [rsi]; mov rcx, rsi; call [rax+0x480]` (_Implementation) at +0x40; a vtable whose
// slot 0x480 holds a jmp stub to the implementation.
struct MemberThunk {
  test::FakeMemory fake;
  memory::Address thunk = fake.Allocate(0x100);
  memory::Address vtable = fake.Allocate(0x500);
  memory::Address stub = fake.Allocate(16);
  memory::Address implementation = stub + 5 + 0x40;

  MemberThunk() {
    for (std::size_t i = 0; i < 0x100; ++i) fake.Write<uint8_t>(thunk + i, 0x90);
    constexpr std::array<uint8_t, 9> kValidate = {0x48, 0x8B, 0x06, 0xFF, 0x90,
                                                  0x78, 0x04, 0x00, 0x00};
    constexpr std::array<uint8_t, 12> kImplementation = {0x48, 0x8B, 0x06, 0x48, 0x89, 0xF1,
                                                         0xFF, 0x90, 0x80, 0x04, 0x00, 0x00};
    fake.WriteBytes(thunk + 0x20, std::as_bytes(std::span(kValidate)));
    fake.WriteBytes(thunk + 0x40, std::as_bytes(std::span(kImplementation)));
    fake.Write<memory::Address>(vtable + 0x478, 0x1234);
    fake.Write<memory::Address>(vtable + 0x480, stub);
    fake.Write<uint8_t>(stub, 0xE9);
    fake.Write<int32_t>(stub + 1, 0x40);
  }
};

build::Pattern ImplementationCall() {
  build::Pattern pattern;
  REQUIRE(pattern.Parse("48 89 F1 FF 90 ?? ?? ?? ??"));
  return pattern;
}

}  // namespace

TEST_CASE("a member function's implementation is its class's vtable entry the thunk calls") {
  const MemberThunk t;
  const Result<memory::Address> found = build::FindInThunk(t.thunk, 0x100, ImplementationCall(), 3,
                                                           build::Resolve::kVtable, t.vtable);
  CHECK_EQ(found, Result<memory::Address>(t.implementation));
}

TEST_CASE("a virtual call needs a vtable, the match must be one, and the vtable must be readable") {
  const MemberThunk t;
  const Result<memory::Address> no_vtable =
      build::FindInThunk(t.thunk, 0x100, ImplementationCall(), 3, build::Resolve::kVtable);
  REQUIRE_FALSE(no_vtable);
  CHECK_EQ(no_vtable.error().message,
           std::format("the virtual call at +0x46 of the thunk at {:016X} needs its class's vtable",
                       t.thunk));

  const Result<memory::Address> not_a_call = build::FindInThunk(
      t.thunk, 0x100, ImplementationCall(), 0, build::Resolve::kVtable, t.vtable);
  REQUIRE_FALSE(not_a_call);
  CHECK_EQ(not_a_call.error().message,
           std::format("the thunk at {:016X} has no virtual call at +0x43", t.thunk));

  const Result<memory::Address> unreadable =
      build::FindInThunk(t.thunk, 0x100, ImplementationCall(), 3, build::Resolve::kVtable, 0x10);
  REQUIRE_FALSE(unreadable);
  CHECK_EQ(unreadable.error().message, "the vtable at 0000000000000010 can't be read at +0x480");
}

}  // namespace cvap
