// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "base/timing.h"

#include <chrono>
#include <cstddef>
#include <vector>

#include "doctest/doctest.h"

namespace cvap {

namespace {

using std::chrono::microseconds;
using std::chrono::milliseconds;
using std::chrono::nanoseconds;

}  // namespace

TEST_CASE("a timing counts, totals, keeps the worst and the slow ones, until taken") {
  timing::Timing t(milliseconds(50));
  t.Add(milliseconds(10));
  t.Add(milliseconds(70));
  t.Add(milliseconds(50));  // not over 50 ms
  t.Add(milliseconds(20));

  const timing::Summary peeked = t.Peek();
  CHECK_EQ(peeked.count, 4);
  CHECK_EQ(peeked.total, milliseconds(150));
  CHECK_EQ(peeked.worst, milliseconds(70));
  CHECK_EQ(peeked.slow, 1);
  CHECK_EQ(peeked.Mean(), microseconds(37500));

  const timing::Summary taken = t.Take();
  CHECK_EQ(taken.count, 4);
  CHECK_EQ(taken.worst, milliseconds(70));

  const timing::Summary next = t.Peek();  // a new window
  CHECK_EQ(next.count, 0);
  CHECK_EQ(next.total, nanoseconds(0));
  CHECK_EQ(next.worst, nanoseconds(0));
  CHECK_EQ(next.slow, 0);
  CHECK_EQ(next.Mean(), nanoseconds(0));
}

TEST_CASE("a scope adds the time it was open") {
  timing::Timing t(milliseconds(1));
  {
    const timing::Scope scope(t);
    // Busy for 2 ms on the same clock: the duration measured, not a wait for something to happen.
    for (const auto end = timing::Clock::now() + milliseconds(2); timing::Clock::now() < end;) {
    }
  }
  const timing::Summary s = t.Peek();
  CHECK_EQ(s.count, 1);
  CHECK_GE(s.total, milliseconds(2));
  CHECK_EQ(s.worst, s.total);
  CHECK_EQ(s.slow, 1);
}

TEST_CASE("durations and summaries read as people read them") {
  CHECK_EQ(timing::Describe(nanoseconds(850)), "850 ns");
  CHECK_EQ(timing::Describe(nanoseconds(1700)), "1.7 us");
  CHECK_EQ(timing::Describe(microseconds(16700)), "16.7 ms");
  CHECK_EQ(timing::Describe(milliseconds(2310)), "2.31 s");

  timing::Timing t(microseconds(10));
  CHECK_EQ(timing::Describe(t.Peek(), t.Slow()), "none");
  t.Add(microseconds(1));
  t.Add(microseconds(25));
  CHECK_EQ(timing::Describe(t.Peek(), t.Slow()), "2, mean 13.0 us, worst 25.0 us, 1 over 10.0 us");
}

TEST_CASE("the registry lists each timing once, in order, under its name") {
  timing::Timing a(milliseconds(1));
  timing::Timing b(milliseconds(1));
  const std::size_t before = timing::Registered().size();
  timing::Register("test a", &a);
  timing::Register("test b", &b);
  timing::Register("test a again", &a);

  const std::vector<timing::Named> all = timing::Registered();
  REQUIRE_EQ(all.size(), before + 2);
  CHECK_EQ(all.at(before).name, "test a");
  CHECK_EQ(all.at(before).timing, &a);
  CHECK_EQ(all.at(before + 1).name, "test b");
}

}  // namespace cvap
