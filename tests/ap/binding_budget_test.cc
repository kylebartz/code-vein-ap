// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The pinned library's binding formats in the character carrier. Expectations come from
// game-mod-libs archipelago/SPEC.md ("The binding") and the carrier capacity measured in
// research/save.md.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

#include "doctest/doctest.h"
#include "gml/archipelago/items.h"

#include "cv/save_record.h"

namespace cvap {
namespace {

namespace archipelago = gml::archipelago;

constexpr std::string_view kVersion1 = "archipelago-save 1 ";
constexpr std::string_view kVersion2 = "archipelago-save 2 ";

archipelago::SaveBinding Bound() {
  auto binding = archipelago::SaveBinding::Create();
  binding.seed = "seed 100%";
  binding.slot = 1;
  binding.slot_name = "Vein";
  binding.applied_count = 3;
  binding.held.push_back({.index = 1, .kind = archipelago::HoldKind::kTemporary, .reason = "full"});
  binding.pickups.push_back({.player = 1, .location = 591001, .item = 0});
  return binding;
}

// A Found hold with the widest IDs and flags, so only the reason varies.
archipelago::HeldItem FoundHold(int64_t location, std::string reason) {
  return {.item = {.index = -1,
                   .item = std::numeric_limits<int64_t>::min(),
                   .location = location,
                   .player = 1,
                   .flags = std::numeric_limits<unsigned>::max()},
          .kind = archipelago::HoldKind::kUnsupported,
          .reason = std::move(reason)};
}

std::size_t Digits(std::size_t count) { return std::to_string(count).size(); }

// SPEC.md's upper bound for version 2 over the version 1 bytes of the same base fields.
std::size_t Version2Bound(std::size_t version1_bytes, const archipelago::SaveBinding& binding,
                          std::size_t dash_reasons) {
  std::size_t bound = version1_bytes + 12 + Digits(binding.held_found.size()) + (2 * dash_reasons);
  for (const auto& hold : binding.held_found) {
    bound += 56 + std::max<std::size_t>(1, 3 * hold.reason.size());
  }
  return bound;
}

// The binding as the carrier gives it back; fails the test if any step refuses it.
archipelago::SaveBinding ThroughCarrier(const archipelago::SaveBinding& binding) {
  const auto record = cv::EncodeSaveRecord(0, binding.Encode());
  REQUIRE(record);
  const auto line = cv::DecodeSaveRecord(0, *record);
  REQUIRE(line);
  if (!line->has_value()) {
    FAIL("the carrier read back as empty");
    return {};
  }
  const auto decoded = archipelago::SaveBinding::Decode(**line);
  if (!decoded) {
    FAIL("the library rejected the line read back from the carrier");
    return {};
  }
  return *decoded;
}

}  // namespace

TEST_CASE("a binding without held Found items or dash reasons keeps version 1") {
  const auto binding = Bound();
  const auto line = binding.Encode();
  CHECK(line.starts_with(kVersion1));
  CHECK_EQ(line.find("held_found"), std::string::npos);
  const auto restored = ThroughCarrier(binding);
  CHECK_EQ(restored.Encode(), line);
}

TEST_CASE("a version 1 line from the previous pin decodes and re-encodes unchanged") {
  // Written by hand from game-mod-libs 790510d's SPEC.md ("The binding") and the encoder in its
  // src/items.cc, which wrote an empty reason as "-" and decoded "-" back to empty.
  constexpr std::string_view kLine =
      "archipelago-save 1 id 0123456789abcdef applied 3 fp 00000000deadbeef slot 1 seed 12345 "
      "held 2 1:t:- 2:u:full%20bag pickups 1 -1:591001:0 name Vein";
  const auto decoded = archipelago::SaveBinding::Decode(kLine);
  if (!decoded) {
    FAIL("the pinned library rejected a version 1 line");
    return;
  }
  CHECK_EQ(decoded->save_id, "0123456789abcdef");
  CHECK_EQ(decoded->seed, "12345");
  CHECK_EQ(decoded->slot, 1);
  CHECK_EQ(decoded->slot_name, "Vein");
  CHECK_EQ(decoded->applied_count, 3);
  CHECK_EQ(decoded->fingerprint, 0xdeadbeefU);
  REQUIRE_EQ(decoded->held.size(), 2);
  CHECK_EQ(decoded->held[0].index, 1);
  CHECK_EQ(decoded->held[0].kind, archipelago::HoldKind::kTemporary);
  CHECK_EQ(decoded->held[0].reason, "");
  CHECK_EQ(decoded->held[1].kind, archipelago::HoldKind::kUnsupported);
  CHECK_EQ(decoded->held[1].reason, "full bag");
  REQUIRE_EQ(decoded->pickups.size(), 1);
  CHECK_EQ(decoded->pickups[0].player, -1);
  CHECK_EQ(decoded->pickups[0].location, 591001);
  CHECK_EQ(decoded->pickups[0].item, 0);
  CHECK(decoded->held_found.empty());
  CHECK_EQ(decoded->Encode(), kLine);
}

TEST_CASE("held Found items use version 2 within the published growth bound") {
  auto binding = Bound();
  const auto version1 = binding.Encode();
  // '%' escapes to three bytes, the worst case for each reason byte.
  binding.held_found.push_back(FoundHold(std::numeric_limits<int64_t>::max(), "%%%%"));
  binding.held_found.push_back(FoundHold(591002, ""));
  const auto line = binding.Encode();
  CHECK(line.starts_with(kVersion2));
  CHECK_LE(line.size(), Version2Bound(version1.size(), binding, 0));

  auto restored = ThroughCarrier(binding);
  REQUIRE_EQ(restored.held_found.size(), 2);
  CHECK_EQ(restored.held_found[0].reason, "%%%%");
  CHECK_EQ(restored.held_found[1].reason, "");
  CHECK_EQ(restored.Encode(), line);

  // The writer returns to version 1 once the Found holds are resolved.
  restored.held_found.clear();
  CHECK_EQ(restored.Encode(), version1);
}

TEST_CASE("a literal dash in an indexed hold needs version 2 with an empty Found section") {
  auto empty_reason = Bound();
  empty_reason.held[0].reason.clear();
  const std::size_t version1_bytes = empty_reason.Encode().size();
  auto dash = Bound();
  dash.held[0].reason = "-";
  const auto line = dash.Encode();
  CHECK(line.starts_with(kVersion2));
  CHECK_NE(line.find(" held_found 0 "), std::string::npos);
  CHECK_LE(line.size(), Version2Bound(version1_bytes, dash, 1));

  auto restored = ThroughCarrier(dash);
  CHECK_EQ(restored.held[0].reason, "-");
  restored.held[0].reason = "full";
  CHECK(restored.Encode().starts_with(kVersion1));
}

TEST_CASE("the carrier accepts a version 2 binding of exactly 4,096 bytes and rejects one more") {
  auto binding = Bound();
  binding.held_found.push_back(FoundHold(591002, "a"));
  const std::size_t base = binding.Encode().size();
  REQUIRE_LT(base, cv::kSaveRecordLimit);
  binding.held_found[0].reason.append(cv::kSaveRecordLimit - base, 'a');
  REQUIRE_EQ(binding.Encode().size(), cv::kSaveRecordLimit);
  const auto restored = ThroughCarrier(binding);
  CHECK_EQ(restored.Encode(), binding.Encode());

  binding.held_found[0].reason.push_back('a');
  CHECK_FALSE(cv::EncodeSaveRecord(0, binding.Encode()));
}

}  // namespace cvap
