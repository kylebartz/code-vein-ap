// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "base/memory.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>

#include "doctest/doctest.h"

#include "support/fake_memory.h"

namespace cvap {

TEST_CASE("trusted reads come from the fake memory in place") {
  test::FakeMemory fake;
  const memory::Address at = fake.Allocate(16);
  fake.Write<uint32_t>(at + 4, 0xDEADBEEF);
  CHECK_EQ(memory::Read<uint32_t>(at + 4), 0xDEADBEEF);
  CHECK_EQ(memory::Read<uint8_t>(at + 4), 0xEF);  // little-endian, as on x64
  CHECK_EQ(memory::Read<uint32_t>(at), 0);
}

TEST_CASE("a trusted read of fake memory that isn't there is a zero value") {
  test::FakeMemory fake;
  const memory::Address at = fake.Allocate(8);
  CHECK_EQ(memory::Read<uint64_t>(at + 4), 0);  // runs past the region's end
  CHECK_EQ(memory::Read<int>(0), 0);
}

TEST_CASE("guarded reads fail where nothing is mapped") {
  test::FakeMemory fake;
  const memory::Address at = fake.Allocate(8);
  fake.Write<int32_t>(at, -2);
  CHECK_EQ(memory::TryRead<int32_t>(at), std::optional<int32_t>(-2));
  CHECK_FALSE(memory::TryRead<uint64_t>(at + 1).has_value());
  CHECK(memory::CheckedView(at, 9).empty());
  CHECK_EQ(memory::CheckedView(at, 8).size(), 8);
}

TEST_CASE("text reads stop at the terminator") {
  test::FakeMemory fake;
  const memory::Address at = fake.Allocate(64);
  fake.WriteString(at, "/Script/CoreUObject");
  fake.WriteU16string(at + 32, u"Grüße");

  CHECK_EQ(memory::ReadString(at), "/Script/CoreUObject");
  CHECK_EQ(memory::ReadU16string(at + 32), u"Grüße");
  CHECK_EQ(memory::TryReadString(at, 7), std::optional<std::string>("/Script"));
  CHECK_EQ(memory::TryReadString(at, 63), std::optional<std::string>("/Script/CoreUObject"));
}

TEST_CASE("a guarded string read fails when the text runs off the memory") {
  test::FakeMemory fake;
  const memory::Address at = fake.Allocate(4);
  fake.WriteBytes(at, std::as_bytes(std::span("abcd", 4)));  // no terminator in the region
  CHECK_FALSE(memory::TryReadString(at, 10).has_value());
}

TEST_CASE("without fake memory, reads are of the process's own memory") {
  const uint64_t value = 0x0123456789ABCDEF;
  CHECK_EQ(memory::Read<uint64_t>(memory::AddressOf(&value)), value);
  CHECK_EQ(memory::Pointer(memory::AddressOf(&value)), &value);
}

}  // namespace cvap
