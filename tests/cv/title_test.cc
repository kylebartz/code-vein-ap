// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/title.h"

#include <cstdint>

#include "doctest/doctest.h"

namespace cvap::cv {

namespace {
constexpr uint64_t kRetry = TitleLabelWatch::kRetryTicks;
}  // namespace

TEST_CASE("the title label is attempted once per visit to the title") {
  TitleLabelWatch watch;
  CHECK_FALSE(watch.Tick(false, 1));  // loading, not at the title
  CHECK(watch.Tick(true, 2));
  CHECK_FALSE(watch.Tick(true, 3));  // queued, not done yet
  watch.Attempted();
  CHECK_FALSE(watch.Tick(true, 4 + kRetry));

  // A save loads and the player returns to the title: a new visit.
  CHECK_FALSE(watch.Tick(false, 100));
  CHECK(watch.Tick(true, 101));
}

TEST_CASE("an attempt that finds no menu is retried after a pause") {
  TitleLabelWatch watch;
  REQUIRE(watch.Tick(true, 10));
  watch.NotReady(10);
  CHECK_FALSE(watch.Tick(true, 10 + kRetry - 1));
  CHECK(watch.Tick(true, 10 + kRetry));
}

TEST_CASE("leaving the title drops a pending retry's pause") {
  TitleLabelWatch watch;
  REQUIRE(watch.Tick(true, 10));
  watch.NotReady(10);
  CHECK_FALSE(watch.Tick(false, 11));
  CHECK(watch.Tick(true, 12));
}

TEST_CASE("no attempt after the mod stops") {
  TitleLabelWatch watch;
  watch.Stop();
  CHECK_FALSE(watch.Tick(true, 1));
  CHECK_FALSE(watch.Tick(false, 2));
  CHECK_FALSE(watch.Tick(true, 3 + kRetry));
}

TEST_CASE("an attempt queued before the mod stops doesn't run") {
  TitleLabelWatch watch;
  REQUIRE(watch.Tick(true, 1));
  CHECK(watch.Begin());
  watch.Stop();
  CHECK_FALSE(watch.Begin());
}

}  // namespace cvap::cv
