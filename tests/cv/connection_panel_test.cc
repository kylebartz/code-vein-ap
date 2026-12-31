// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/connection_panel.h"

#include <cstdint>
#include <limits>

#include "doctest/doctest.h"

#include "base/error.h"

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

TEST_CASE("automatic Stats settles the same tree and selection between actual inspections") {
  ConnectionPanelWatch watch;
  using Work = ConnectionPanelWatch::Work;
  const StatsOwner first{.tree = ue::Object{1}, .selected = ue::Object{2}};
  const StatsOwner second{.tree = ue::Object{3}, .selected = ue::Object{2}};
  const StatsOwner third{.tree = ue::Object{3}, .selected = ue::Object{4}};
  CHECK_FALSE(watch.Automatic());
  CHECK_FALSE(watch.ShouldMount(first, 0));

  watch.SetAutomatic(true);
  REQUIRE(watch.PreviewTick(false, true, 1));
  CHECK_FALSE(watch.PreviewTick(false, true, 35));
  REQUIRE(watch.Begin() == Work::kInspect);
  CHECK_FALSE(watch.ShouldMount(first, 35));
  CHECK_FALSE(watch.PreviewTick(false, true, 40));

  auto inspect = [&](StatsOwner owner, uint64_t tick) {
    REQUIRE(watch.PreviewTick(false, true, tick));
    REQUIRE(watch.Begin() == Work::kInspect);
    return watch.ShouldMount(owner, tick);
  };

  CHECK_FALSE(inspect(second, 41));
  CHECK_FALSE(inspect(third, 47));
  CHECK(inspect(third, 53));
  REQUIRE(watch.PreviewTick(true, true, 54));
  CHECK(watch.Begin() == Work::kInspect);

  // After dismissal, a new owner or one missing sample cannot start a remount loop.
  watch.SetAutomatic(true);
  CHECK_FALSE(inspect(first, 60));
  CHECK_FALSE(inspect(first, 66));
  CHECK_FALSE(inspect({}, 72));
  CHECK_FALSE(inspect(first, 78));
  CHECK_FALSE(inspect(first, 84));
  CHECK_FALSE(inspect({}, 90));
  CHECK_FALSE(inspect({}, 96));
  CHECK_FALSE(inspect(first, 102));
  CHECK(inspect(first, 108));
}

TEST_CASE("inventory cursor changes only one current owner and restores only its own change") {
  // The stock field menu auto-hides. Other MenuBase instances can already keep the cursor
  // (research/connection-ui.md, Stock cursor ownership).
  InventoryCursorState state;
  const InventoryOwner first{.menu = ue::Object{1}, .name = {.index = 2}};
  const InventoryOwner second{.menu = ue::Object{1}, .name = {.index = 3}};
  int reads = 0;
  int changes = 0;
  const auto read = [&](InventoryOwner owner) -> Result<bool> {
    ++reads;
    return owner == second;
  };
  const auto write = [&](InventoryOwner owner, bool enabled) -> Result<void> {
    CHECK(owner == first);
    CHECK(enabled == (changes == 0));
    ++changes;
    return {};
  };

  REQUIRE(state.Update(first, read, write));
  REQUIRE(state.Update(first, read, write));
  CHECK_EQ(reads, 1);
  CHECK_EQ(changes, 1);

  REQUIRE(state.Update(second, read, write));
  CHECK_EQ(reads, 2);
  CHECK_EQ(changes, 2);
  REQUIRE(state.Update({}, read, write));
  CHECK_EQ(changes, 2);
}

TEST_CASE("inventory cursor retains failed cleanup across reload and blocks a replacement") {
  InventoryCursorState state;
  const InventoryOwner first{.menu = ue::Object{1}, .name = {.index = 2}};
  const InventoryOwner next{.menu = ue::Object{3}, .name = {.index = 4}};
  int attempts = 0;
  const auto read = [](InventoryOwner) -> Result<bool> { return false; };
  const auto write = [&](InventoryOwner owner, bool enabled) -> Result<void> {
    ++attempts;
    CHECK(owner == first);
    CHECK(enabled == (attempts == 1));
    if (attempts < 3) return Fail("unreadable after setter");
    return {};
  };

  CHECK_FALSE(state.Update(first, read, write));
  CHECK_FALSE(state.Update(next, read, write));
  auto reloaded = state;
  REQUIRE(reloaded.Update({}, read, write));
  REQUIRE(reloaded.Update({}, read, write));
  CHECK_EQ(attempts, 3);
}

TEST_CASE("the automatic Stats watch stays armed through a missing owner and settles again") {
  ConnectionPanelWatch watch;
  const StatsOwner owner{.tree = ue::Object{1}, .selected = ue::Object{2}};
  watch.SetAutomatic(true);
  CHECK_FALSE(watch.ShouldMount(owner, 1));
  CHECK_FALSE(watch.ShouldMount({}, 7));
  REQUIRE(watch.Automatic());
  CHECK_FALSE(watch.ShouldMount(owner, 13));
  CHECK(watch.ShouldMount(owner, 19));
}

TEST_CASE("automatic Stats departure before any job disarms even while hidden") {
  ConnectionPanelWatch watch;
  watch.SetAutomatic(true);
  REQUIRE(watch.PreviewTick(false, false, 1));
  CHECK_FALSE(watch.Automatic());
  CHECK(watch.Begin() == ConnectionPanelWatch::Work::kRemove);
  CHECK_FALSE(watch.PreviewTick(false, true, 2));
}

TEST_CASE("automatic Stats disarms despite a delayed inspection") {
  ConnectionPanelWatch watch;
  using Work = ConnectionPanelWatch::Work;
  watch.SetAutomatic(true);
  REQUIRE(watch.PreviewTick(false, true, 1));
  SUBCASE("departure then fast return") {
    CHECK_FALSE(watch.PreviewTick(false, false, 2));
    CHECK_FALSE(watch.Automatic());
    CHECK_FALSE(watch.PreviewTick(false, true, 3));
    CHECK(watch.Begin() == Work::kRemove);
  }
  SUBCASE("disabled") {
    watch.SetAutomatic(false);
    CHECK(watch.Begin() == Work::kSkip);
  }
  SUBCASE("shutdown") {
    watch.RequestStop();
    CHECK(watch.Begin() == Work::kRemove);
  }
  CHECK_FALSE(watch.Automatic());
  CHECK_FALSE(watch.PreviewTick(false, true, 100));
}

TEST_CASE("automatic Stats rearming cannot inherit pending work or partial settlement") {
  ConnectionPanelWatch watch;
  const StatsOwner owner{.tree = ue::Object{1}, .selected = ue::Object{2}};
  watch.SetAutomatic(true);
  CHECK_FALSE(watch.ShouldMount(owner, 1));
  REQUIRE(watch.PreviewTick(false, true, 7));
  watch.SetAutomatic(false);
  watch.SetAutomatic(true);
  CHECK(watch.Begin() == ConnectionPanelWatch::Work::kSkip);
  REQUIRE(watch.PreviewTick(false, true, 8));
  REQUIRE(watch.Begin() == ConnectionPanelWatch::Work::kInspect);
  CHECK_FALSE(watch.ShouldMount(owner, 8));
  watch.RequestStop();
  CHECK_FALSE(watch.ShouldMount(owner, 14));
}

}  // namespace cvap::cv
