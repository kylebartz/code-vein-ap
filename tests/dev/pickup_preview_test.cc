// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "dev/pickup_preview.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "doctest/doctest.h"

#include "base/error.h"

namespace cvap::dev {
namespace {

struct Rows {
  std::vector<std::u16string> labels;
  std::vector<int> counts;

  Result<void> Add(std::u16string_view label, int count) {
    labels.emplace_back(label);
    counts.push_back(count);
    return {};
  }

  PreviewRow Sink() {
    return [this](auto label, int count) { return Add(label, count); };
  }
};

TEST_CASE("pickup preview decodes the two host words exactly once") {
  Rows rows;

  REQUIRE(PreviewSend("Progressive\037Hookshot", "Alice\037雪", rows.Sink()));
  REQUIRE(PreviewSend("100%\037%20", "O'Neal", rows.Sink()));

  CHECK_EQ(rows.labels,
           std::vector<std::u16string>{u"Alice 雪's Progressive Hookshot", u"O'Neal's 100% %20"});
  CHECK_EQ(rows.counts, std::vector<int>{1, 1});
}

TEST_CASE("pickup preview preserves a maximum pair without trimming") {
  Rows rows;
  std::string alias;
  for (int i = 0; i < 128; ++i) alias += "É";

  REQUIRE(PreviewSend(std::string(256, '%'), alias, rows.Sink()));

  REQUIRE_EQ(rows.labels.size(), 1U);
  CHECK_EQ(rows.labels.front(), std::u16string(128, u'É') + u"'s " + std::u16string(256, u'%'));
}

TEST_CASE("pickup preview rejects invalid names without a row") {
  Rows rows;

  for (const std::string& bad :
       {std::string(), std::string("\037"), std::string("a\nb"), std::string("a\0b", 3),
        std::string("\xFF"), std::string("a\tb"), std::string("a\u2028b"), std::string(257, 'a')}) {
    CHECK_FALSE(PreviewSend(bad, "Alice", rows.Sink()));
    CHECK_FALSE(PreviewSend("Bow", bad, rows.Sink()));
  }

  CHECK(rows.labels.empty());
}

TEST_CASE("pickup preview mixes stock and custom entries in submission order") {
  for (const int size : {8, 12}) {
    Rows rows;

    REQUIRE(PreviewBurst(size, rows.Sink()));

    REQUIRE_EQ(rows.labels.size(), static_cast<std::size_t>(size));
    REQUIRE_EQ(rows.counts.size(), rows.labels.size());

    for (std::size_t i = 0; i < rows.labels.size() / 2; ++i) {
      CHECK(rows.labels[2 * i].empty());
      CHECK_EQ(rows.counts[2 * i], i + 1);
      CHECK_FALSE(rows.labels[(2 * i) + 1].empty());
      CHECK_EQ(rows.counts[(2 * i) + 1], 1);
    }

    CHECK_EQ(rows.labels[1], u"Alice's Hookshot");
    CHECK_EQ(rows.labels[7], rows.labels[1]);
  }
}

TEST_CASE("pickup preview lengths include wide and narrow and long Unicode names") {
  Rows rows;

  REQUIRE(PreviewLengths(rows.Sink()));

  REQUIRE_EQ(rows.labels.size(), 8U);
  CHECK_EQ(rows.labels.front(), u"Alice's Hookshot");
  CHECK_EQ(rows.labels[3], u"雪's Titanite Shard");
  CHECK_EQ(rows.labels[4], u"iiiiiiiiiiiiiiii's Hookshot");
  CHECK_EQ(rows.labels[5], u"WWWWWWWWWWWWWWWW's Hookshot");
  CHECK_EQ(rows.labels.back(), u"Bartholomew_1234's Progressive Bow of Light and Shadow Upgrade");

  for (const int count : rows.counts) CHECK_EQ(count, 1);
}

TEST_CASE("pickup preview rejects other sizes and never retries a refused row") {
  int calls = 0;
  const PreviewRow stop = [&](std::u16string_view, int) -> Result<void> {
    ++calls;
    if (calls == 5) return Fail("lost HUD");
    return {};
  };

  for (const int size : {-1, 0, 1, 7, 9, 13}) CHECK_FALSE(PreviewBurst(size, stop));
  CHECK_EQ(calls, 0);

  SUBCASE("burst") { CHECK_FALSE(PreviewBurst(12, stop)); }
  SUBCASE("lengths") { CHECK_FALSE(PreviewLengths(stop)); }

  CHECK_EQ(calls, 5);
}
}  // namespace
}  // namespace cvap::dev
