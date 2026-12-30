// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/connection_panel.h"

#include <limits>

#include "doctest/doctest.h"

namespace cvap::cv {

TEST_CASE("only a measured Stats footer inside the observed Steam frame fits") {
  CHECK(PreviewFits(3840, 2160, 2, 680, 84));
  CHECK_FALSE(PreviewFits(1920, 1080, 1, 600, 60));
  CHECK_FALSE(PreviewFits(3840, 2160, 1, 600, 60));
  CHECK_FALSE(PreviewFits(3840, 2160, 2, 681, 60));
  CHECK_FALSE(PreviewFits(3840, 2160, 2, 600, 85));
  CHECK_FALSE(PreviewFits(3840, 2160, 2, 0, 0));
  CHECK_FALSE(PreviewFits(3840, 2160, 2, 40, 8));
  CHECK_FALSE(PreviewFits(3840, 2160, 2, std::numeric_limits<float>::quiet_NaN(), 60));
}

TEST_CASE("departure before the first preview inspection still retires the panel") {
  ConnectionPanelWatch watch;
  REQUIRE(watch.PreviewTick(true, false, 1));
  CHECK(watch.Begin() == ConnectionPanelWatch::Work::kRemove);
}

TEST_CASE("an explicit preview monitors every frame until dismissal") {
  ConnectionPanelWatch watch;
  CHECK_FALSE(watch.PreviewTick(false, true, 1));
  REQUIRE(watch.PreviewTick(true, true, 2));
  CHECK(watch.Begin() == ConnectionPanelWatch::Work::kInspect);
  REQUIRE(watch.PreviewTick(true, true, 3));
  CHECK_FALSE(watch.PreviewTick(true, false, 4));
  CHECK(watch.Begin() == ConnectionPanelWatch::Work::kRemove);
  CHECK_FALSE(watch.PreviewTick(false, true, 5));
  watch.RequestStop();
  REQUIRE(watch.PreviewTick(true, true, 6));
  CHECK(watch.Begin() == ConnectionPanelWatch::Work::kRemove);
  CHECK_FALSE(watch.PreviewTick(true, true, 7));
}

TEST_CASE("the field panel queues once and cleans up even across a fast return") {
  ConnectionPanelWatch watch;
  CHECK_FALSE(watch.Tick(false, 1));
  CHECK(watch.Tick(true, 2));
  CHECK_FALSE(watch.Tick(true, 3));
  CHECK(watch.Begin() == ConnectionPanelWatch::Work::kInspect);
  CHECK_FALSE(watch.Tick(true, 4));
  CHECK(watch.Tick(true, 60));
  CHECK_FALSE(watch.Tick(false, 61));
  CHECK_FALSE(watch.Tick(true, 62));
  CHECK(watch.Begin() == ConnectionPanelWatch::Work::kRemove);
  CHECK(watch.Tick(true, 63));
  CHECK(watch.Begin() == ConnectionPanelWatch::Work::kInspect);
  CHECK(watch.Tick(false, 64));
  CHECK(watch.Begin() == ConnectionPanelWatch::Work::kRemove);
  CHECK_FALSE(watch.Tick(false, 65));
}

TEST_CASE("shutdown retires a pending field panel inspection") {
  ConnectionPanelWatch watch;
  REQUIRE(watch.Tick(true, 1));
  watch.Stop();
  CHECK(watch.Begin() == ConnectionPanelWatch::Work::kSkip);
  CHECK_FALSE(watch.Tick(true, 100));
}

TEST_CASE("field panel shutdown timeout leaves only cleanup when ticks resume") {
  ConnectionPanelWatch watch;
  REQUIRE(watch.Tick(true, 1));
  SUBCASE("inspection is already pending") {
    watch.RequestStop();
    CHECK_FALSE(watch.Tick(true, 100));
  }
  SUBCASE("inspection began before shutdown") {
    REQUIRE(watch.Begin() == ConnectionPanelWatch::Work::kInspect);
    watch.RequestStop();
    CHECK(watch.Stopping());
    REQUIRE(watch.Tick(true, 2));
  }
  // The timed shutdown callback never ran. Resume before the queue closes.
  CHECK(watch.Begin() == ConnectionPanelWatch::Work::kRemove);
  CHECK_FALSE(watch.Tick(true, 200));
  CHECK(watch.Begin() == ConnectionPanelWatch::Work::kSkip);
}

}  // namespace cvap::cv
