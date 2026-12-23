#include "base/memory.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>

#include <doctest/doctest.h>

#include "support/fake_memory.hpp"

namespace cvap {

TEST_CASE("trusted reads come from the fake memory in place") {
  test::FakeMemory fake;
  const memory::Address at = fake.allocate(16);
  fake.write<std::uint32_t>(at + 4, 0xDEADBEEF);
  CHECK(memory::read<std::uint32_t>(at + 4) == 0xDEADBEEF);
  CHECK(memory::read<std::uint8_t>(at + 4) == 0xEF);  // little-endian, as on x64
  CHECK(memory::read<std::uint32_t>(at) == 0);
}

TEST_CASE("a trusted read of fake memory that isn't there is a zero value") {
  test::FakeMemory fake;
  const memory::Address at = fake.allocate(8);
  CHECK(memory::read<std::uint64_t>(at + 4) == 0);  // runs past the region's end
  CHECK(memory::read<int>(0) == 0);
}

TEST_CASE("guarded reads fail where nothing is mapped") {
  test::FakeMemory fake;
  const memory::Address at = fake.allocate(8);
  fake.write<std::int32_t>(at, -2);
  CHECK(memory::try_read<std::int32_t>(at) == std::optional<std::int32_t>(-2));
  CHECK_FALSE(memory::try_read<std::uint64_t>(at + 1).has_value());
  CHECK(memory::checked_view(at, 9).empty());
  CHECK(memory::checked_view(at, 8).size() == 8);
}

TEST_CASE("text reads stop at the terminator") {
  test::FakeMemory fake;
  const memory::Address at = fake.allocate(64);
  fake.write_string(at, "/Script/CoreUObject");
  fake.write_u16string(at + 32, u"Grüße");

  CHECK(memory::read_string(at) == "/Script/CoreUObject");
  CHECK(memory::read_u16string(at + 32) == u"Grüße");
  CHECK(memory::try_read_string(at, 7) == std::optional<std::string>("/Script"));
  CHECK(memory::try_read_string(at, 63) == std::optional<std::string>("/Script/CoreUObject"));
}

TEST_CASE("a guarded string read fails when the text runs off the memory") {
  test::FakeMemory fake;
  const memory::Address at = fake.allocate(4);
  fake.write_bytes(at, std::as_bytes(std::span("abcd", 4)));  // no terminator in the region
  CHECK_FALSE(memory::try_read_string(at, 10).has_value());
}

TEST_CASE("without fake memory, reads are of the process's own memory") {
  const std::uint64_t value = 0x0123456789ABCDEF;
  CHECK(memory::read<std::uint64_t>(memory::address(&value)) == value);
  CHECK(memory::pointer(memory::address(&value)) == &value);
}

}  // namespace cvap
