// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/connection_panel.h"

#include <cstdint>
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

TEST_CASE("Settings opens and closes only after a captured hold and a matching toggle") {
  SettingsWatch watch;
  using Change = SettingsWatch::Change;
  CHECK(watch.Observe({}) == Change::kNone);
  const SettingsSample press{.pressed = true, .captured = true, .hovered = true};
  CHECK(watch.Observe(press) == Change::kNone);
  CHECK(watch.Observe(press) == Change::kNone);

  CHECK(watch.Observe({.hovered = true, .checked = true}) == Change::kShow);
  CHECK(watch.Observe({.checked = true}) == Change::kNone);
  auto close = press;
  close.checked = true;
  CHECK(watch.Observe(close) == Change::kNone);
  CHECK(watch.Observe({.hovered = true}) == Change::kHide);
  CHECK(watch.Observe({}) == Change::kNone);
}

TEST_CASE("Settings refuses ambiguous native samples or keyboard focus") {
  using Change = SettingsWatch::Change;
  for (const auto sample :
       {SettingsSample{.pressed = true, .hovered = true}, SettingsSample{.captured = true},
        SettingsSample{.hovered = true, .checked = true}, SettingsSample{.focused = true}}) {
    SettingsWatch watch;
    CHECK(watch.Observe(sample) == Change::kRetire);
  }

  for (const auto sample :
       {SettingsSample{.checked = true},
        SettingsSample{.pressed = true, .captured = true, .hovered = true, .checked = true},
        SettingsSample{.pressed = true, .captured = true},
        SettingsSample{.pressed = true, .hovered = true},
        SettingsSample{.hovered = true, .checked = true, .focused = true}}) {
    SettingsWatch watch;
    REQUIRE(watch.Observe({.pressed = true, .captured = true, .hovered = true}) == Change::kNone);
    CHECK(watch.Observe(sample) == Change::kRetire);
  }
}

TEST_CASE("Settings lost capture cannot leave a pending press for a later toggle") {
  SettingsWatch watch;
  using Change = SettingsWatch::Change;
  REQUIRE(watch.Observe({.pressed = true, .captured = true, .hovered = true}) == Change::kNone);
  CHECK(watch.Observe({}) == Change::kNone);
  CHECK(watch.Observe({.hovered = true, .checked = true}) == Change::kRetire);
}

TEST_CASE("Settings reports native hit targets once per view and rejects conflicting hover") {
  SettingsWatch watch;
  using Change = SettingsWatch::Change;
  CHECK(watch.Observe({.hovered = true}) == Change::kToggleHover);
  CHECK(watch.Observe({.hovered = true}) == Change::kNone);
  CHECK(watch.Observe({.pressed = true, .captured = true, .hovered = true}) == Change::kNone);
  REQUIRE(watch.Observe({.hovered = true, .checked = true}) == Change::kShow);

  CHECK(watch.Observe({.checked = true, .dimmer_hovered = true}) == Change::kDimmerHover);
  CHECK(watch.Observe({.checked = true, .dimmer_hovered = true}) == Change::kNone);
  CHECK(watch.Observe({.hovered = true, .checked = true}) == Change::kToggleHover);
  CHECK(watch.Observe({.hovered = true, .checked = true, .dimmer_hovered = true}) ==
        Change::kRetire);

  SettingsWatch hidden;
  CHECK(hidden.Observe({.dimmer_hovered = true}) == Change::kRetire);
}

TEST_CASE("Settings accounts for both footer pieces and the whole dimmed dialog") {
  CHECK(SettingsFit(504, 84, 160, 84, 680, 260));
  CHECK_FALSE(SettingsFit(505, 84, 160, 84, 680, 260));
  CHECK_FALSE(SettingsFit(504, 85, 160, 84, 680, 260));
  CHECK_FALSE(SettingsFit(504, 84, 161, 84, 680, 260));
  CHECK_FALSE(SettingsFit(504, 84, 160, 85, 680, 260));
  CHECK_FALSE(SettingsFit(504, 84, 160, 84, 681, 260));
  CHECK_FALSE(SettingsFit(504, 84, 160, 84, 680, 261));
  CHECK_FALSE(SettingsFit(40, 8, 140, 72, 560, 240));
  CHECK_FALSE(SettingsFit(480, 70, 0, 72, 560, 240));
  CHECK_FALSE(SettingsFit(480, 70, 140, 72, 40, 8));
  CHECK_FALSE(SettingsFit(480, 70, 140, std::numeric_limits<float>::quiet_NaN(), 560, 240));
}

}  // namespace cvap::cv
