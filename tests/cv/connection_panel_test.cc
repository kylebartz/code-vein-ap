// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/connection_panel.h"

#include <cstdint>
#include <limits>
#include <map>
#include <utility>
#include <vector>

#include "doctest/doctest.h"

#include "base/error.h"
#include "base/memory.h"
#include "cv/fake_game_thread.h"
#include "support/fake_memory.h"
#include "ue/containers.h"
#include "ue/fake_engine.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

// A recorded root whose border or tree is briefly held by the load guard must stay recorded,
// and be removed once both are usable again (docs/standards/hot-reload.md).
TEST_CASE("a busy recorded panel keeps its record until it can be removed") {
  test::FakeMemory memory;
  test::FakeEngine engine{memory};
  ue::SetGlobals(engine.Globals());
  const auto tree = engine.AddObject("WidgetTree_0", engine.ObjectClass());
  const auto border = engine.AddObject("Border_0", engine.ObjectClass(), tree);
  const auto other = engine.AddObject("Border_1", engine.ObjectClass(), tree);
  const auto set_busy = [&](memory::Address object, bool busy) {
    memory.Write<int32_t>(object + test::FakeEngine::kObjectFlags,
                          busy ? test::FakeEngine::kRfNeedLoad : 0);
  };

  test::OnGameThread([&](ue::GameThread thread) {
    const ue::Object border_object(border);
    const ue::Object tree_object(tree);
    const int border_index = ue::ObjectIndex(border_object);
    const int tree_index = ue::ObjectIndex(tree_object);
    CHECK(ProbeRecorded(thread, border_index, border_object) == RecordedSlot::kLive);
    // Another object in the slot, or no object, is a replacement, not a delay.
    CHECK(ProbeRecorded(thread, ue::ObjectIndex(ue::Object(other)), border_object) ==
          RecordedSlot::kGone);
    CHECK(ProbeRecorded(thread, border_index, {}) == RecordedSlot::kGone);

    MountedPanel panel{.border = border_object,
                       .index = border_index,
                       .tree = tree_object,
                       .tree_index = tree_index};
    std::vector<std::pair<ue::Object, ue::Object>> detached;
    const auto probe = [thread](int index, ue::Object object) {
      return ProbeRecorded(thread, index, object);
    };
    const auto detach = [&](ue::Object root, ue::Object owner) {
      detached.emplace_back(root, owner);
    };

    for (const auto busy : {border, tree}) {
      set_busy(busy, true);
      CHECK(ProbeRecorded(thread, ue::ObjectIndex(ue::Object(busy)), ue::Object(busy)) ==
            RecordedSlot::kBusy);
      CHECK_FALSE(panel.Retire(probe, detach));
      CHECK(panel.Pending());
      const auto status = panel.CheckRemoved();
      CHECK_FALSE(status);
      if (!status) CHECK_EQ(status.error().message, "Settings panel removal pending");
      CHECK(panel.border == border_object);
      CHECK(panel.tree_index == tree_index);
      CHECK(detached.empty());
      set_busy(busy, false);
    }

    CHECK(panel.Retire(probe, detach));
    CHECK_FALSE(panel.Pending());
    CHECK(panel.CheckRemoved());
    REQUIRE(detached.size() == 1);
    CHECK(detached[0].first == border_object);
    CHECK(detached[0].second == tree_object);
    CHECK(panel.Retire(probe, detach));
    CHECK_EQ(detached.size(), 1);

    // A replaced border is forgotten without touching whatever now holds the slot.
    MountedPanel replaced{.border = border_object,
                          .index = ue::ObjectIndex(ue::Object(other)),
                          .tree = tree_object,
                          .tree_index = tree_index};
    CHECK(replaced.Retire(probe, detach));
    CHECK_FALSE(replaced.Pending());
    CHECK_EQ(detached.size(), 1);
  });
}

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

// A fake menu flag per owner: the stock default is on (MenuBase constructor,
// research/connection-ui.md, "Stock cursor ownership").
struct FakeMenuMouse {
  std::map<int32_t, bool> enabled;
  std::vector<std::pair<int32_t, bool>> writes;
  int fail_writes = 0;
  int32_t replaced = -1;

  [[nodiscard]] auto Read() {
    return [this](const InventoryOwner& owner) -> Result<bool> {
      return enabled.at(owner.menu_index);
    };
  }
  // As WriteMouse: a replaced owner is never written, and a restore on it succeeds.
  [[nodiscard]] auto Write() {
    return [this](const InventoryOwner& owner, bool value) -> Result<void> {
      if (owner.menu_index == replaced) {
        if (value) return {};
        return Fail("owner changed");
      }
      if (fail_writes > 0) {
        --fail_writes;
        enabled[owner.menu_index] = value;
        return Fail("readback mismatch");
      }
      writes.emplace_back(owner.menu_index, value);
      enabled[owner.menu_index] = value;
      return {};
    };
  }
};

TEST_CASE("the Settings mouse gate switches stock dispatch off only for the open view") {
  const InventoryOwner menu{.menu = ue::Object{1}, .name = {.index = 2}, .menu_index = 5};
  FakeMenuMouse fake;
  fake.enabled = {{5, true}};
  MenuMouseGate gate;
  REQUIRE(gate.Close(menu, fake.Read(), fake.Write()));
  CHECK(gate.Closed());
  CHECK_FALSE(fake.enabled.at(5));
  // A second inspection of the same open view writes nothing more.
  REQUIRE(gate.Close(menu, fake.Read(), fake.Write()));
  REQUIRE(gate.Open(fake.Write()));
  CHECK_FALSE(gate.Closed());
  CHECK(fake.enabled.at(5));
  REQUIRE(gate.Open(fake.Write()));
  CHECK(fake.writes == std::vector<std::pair<int32_t, bool>>{{5, false}, {5, true}});
}

TEST_CASE("the Settings mouse gate leaves an initially disabled menu off") {
  const InventoryOwner menu{.menu = ue::Object{1}, .name = {.index = 2}, .menu_index = 5};
  FakeMenuMouse fake;
  fake.enabled = {{5, false}};
  MenuMouseGate gate;
  REQUIRE(gate.Close(menu, fake.Read(), fake.Write()));
  CHECK_FALSE(gate.Closed());
  REQUIRE(gate.Open(fake.Write()));
  CHECK_FALSE(fake.enabled.at(5));
  CHECK(fake.writes.empty());
}

TEST_CASE("the Settings mouse gate keeps a failed write's obligation until a restore succeeds") {
  const InventoryOwner menu{.menu = ue::Object{1}, .name = {.index = 2}, .menu_index = 5};
  FakeMenuMouse fake;
  fake.enabled = {{5, true}};
  fake.fail_writes = 1;
  MenuMouseGate gate;
  // The setter ran but its readback failed: the flag may be off.
  CHECK_FALSE(gate.Close(menu, fake.Read(), fake.Write()));
  CHECK(gate.Closed());
  // A busy menu on the first restore; the next attempt, or a later load, finishes it.
  fake.fail_writes = 1;
  CHECK_FALSE(gate.Open(fake.Write()));
  CHECK(gate.Closed());
  auto reloaded = gate;
  REQUIRE(reloaded.Open(fake.Write()));
  CHECK_FALSE(reloaded.Closed());
  CHECK(fake.enabled.at(5));
}

TEST_CASE("the Settings mouse gate rechecks the flag before reopening on a held menu") {
  const InventoryOwner menu{.menu = ue::Object{1}, .name = {.index = 2}, .menu_index = 5};
  FakeMenuMouse fake;
  fake.enabled = {{5, true}};
  MenuMouseGate gate;
  REQUIRE(gate.Close(menu, fake.Read(), fake.Write()));
  // The restore's setter ran, but its readback failed: stock dispatch is back on.
  fake.fail_writes = 1;
  CHECK_FALSE(gate.Open(fake.Write()));
  REQUIRE(gate.Closed());
  REQUIRE(fake.enabled.at(5));
  // Reopening the view before the retry must switch it off again.
  REQUIRE(gate.Close(menu, fake.Read(), fake.Write()));
  CHECK_FALSE(fake.enabled.at(5));
  // While it stays off, a further inspection writes nothing.
  const auto writes = fake.writes.size();
  REQUIRE(gate.Close(menu, fake.Read(), fake.Write()));
  CHECK_EQ(fake.writes.size(), writes);
  REQUIRE(gate.Open(fake.Write()));
  CHECK(fake.enabled.at(5));
}

TEST_CASE(
    "restoring the Settings mouse gate keeps the obligation while declarations are unresolved") {
  test::FakeMemory memory;
  test::FakeEngine engine{memory};
  ue::SetGlobals(engine.Globals());
  const auto menu = engine.AddObject("WDT_FieldMenu_C_0", engine.ObjectClass());

  test::OnGameThread([&](ue::GameThread thread) {
    const ue::Object object(menu);
    const InventoryOwner owner{
        .menu = object, .name = ue::NameOf(object), .menu_index = ue::ObjectIndex(object)};
    FakeMenuMouse fake;
    fake.enabled = {{owner.menu_index, true}};
    MenuMouseGate gate;
    REQUIRE(gate.Close(owner, fake.Read(), fake.Write()));
    // A shutdown or a later load before the menu types resolve: the live menu would fail
    // the class check, which must not count as a replacement.
    CHECK_FALSE(RestoreMenuMouse(thread, gate));
    CHECK(gate.Closed());
  });
}

TEST_CASE("the Settings mouse gate never touches a replacement menu") {
  const InventoryOwner first{.menu = ue::Object{1}, .name = {.index = 2}, .menu_index = 5};
  const InventoryOwner next{.menu = ue::Object{3}, .name = {.index = 4}, .menu_index = 6};
  FakeMenuMouse fake;
  fake.enabled = {{5, true}, {6, true}};
  MenuMouseGate gate;
  REQUIRE(gate.Close(first, fake.Read(), fake.Write()));
  // A second view on another menu before the first is restored is refused.
  CHECK_FALSE(gate.Close(next, fake.Read(), fake.Write()));
  CHECK(fake.enabled.at(6));
  // The first menu went away: restoring forgets it without a write.
  fake.replaced = 5;
  REQUIRE(gate.Open(fake.Write()));
  CHECK_FALSE(gate.Closed());
  REQUIRE(gate.Close(next, fake.Read(), fake.Write()));
  REQUIRE(gate.Open(fake.Write()));
  CHECK(fake.writes == std::vector<std::pair<int32_t, bool>>{{5, false}, {6, false}, {6, true}});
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

TEST_CASE("a native Settings click opens the view and a second closes it, without a sampled hold") {
  SettingsWatch watch;
  using Change = SettingsWatch::Change;
  CHECK(watch.Observe({}) == Change::kNone);
  REQUIRE(watch.Observe({.hovered = true}) == Change::kToggleHover);
  // A click shorter than the inspection interval is seen only as the toggled level.
  CHECK(watch.Observe({.hovered = true, .checked = true}) == Change::kShow);
  CHECK(watch.Visible());
  CHECK(watch.Observe({.checked = true}) == Change::kNone);
  REQUIRE(watch.Observe({.hovered = true, .checked = true}) == Change::kToggleHover);
  CHECK(watch.Observe({}) == Change::kHide);
  CHECK_FALSE(watch.Visible());
  CHECK(watch.Observe({}) == Change::kNone);
}

TEST_CASE("a held Settings press defers the view until release and nets out a double click") {
  SettingsWatch watch;
  using Change = SettingsWatch::Change;
  REQUIRE(watch.Observe({.hovered = true}) == Change::kToggleHover);
  const SettingsSample held{.pressed = true, .captured = true, .hovered = true};
  CHECK(watch.Observe(held) == Change::kNone);
  auto again = held;
  again.checked = true;
  // The first click toggled; the second is still held.
  CHECK(watch.Observe(again) == Change::kNone);
  CHECK(watch.Observe({.hovered = true}) == Change::kNone);
  CHECK_FALSE(watch.Visible());

  // Dragging off keeps capture; releasing outside never toggles.
  CHECK(watch.Observe({.pressed = true, .captured = true}) == Change::kNone);
  CHECK(watch.Observe({}) == Change::kNone);
  auto opened = held;
  opened.checked = false;
  CHECK(watch.Observe(opened) == Change::kNone);
  CHECK(watch.Observe({.hovered = true, .checked = true}) == Change::kShow);
}

TEST_CASE("Settings retires on focus or an inconsistent native state") {
  using Change = SettingsWatch::Change;
  for (const auto sample :
       {SettingsSample{.focused = true}, SettingsSample{.pressed = true, .hovered = true},
        SettingsSample{.captured = true}, SettingsSample{.dimmer_hovered = true},
        SettingsSample{.checked = true, .focused = true}}) {
    SettingsWatch watch;
    CHECK(watch.Observe(sample) == Change::kRetire);
  }

  SettingsWatch shown;
  REQUIRE(shown.Observe({.hovered = true}) == Change::kToggleHover);
  REQUIRE(shown.Observe({.checked = true}) == Change::kShow);
  CHECK(shown.Observe({.hovered = true, .checked = true, .dimmer_hovered = true}) ==
        Change::kRetire);
}

TEST_CASE("a Settings click needs an instrumented hover on the control in the same view") {
  using Change = SettingsWatch::Change;
  SettingsWatch unseen;
  // A held press is not a hover report.
  CHECK(unseen.Observe({.pressed = true, .captured = true, .hovered = true}) == Change::kNone);
  CHECK(unseen.Observe({.hovered = true, .checked = true}) == Change::kRetire);

  SettingsWatch moved;
  REQUIRE(moved.Observe({.hovered = true}) == Change::kToggleHover);
  REQUIRE(moved.Observe({.checked = true}) == Change::kShow);
  // Passing over the dimmer resets the hover; closing needs the control again.
  REQUIRE(moved.Observe({.checked = true, .dimmer_hovered = true}) == Change::kDimmerHover);
  CHECK(moved.Observe({}) == Change::kRetire);
}

TEST_CASE("every Settings transition and dimmer crossing needs a fresh control hover") {
  using Change = SettingsWatch::Change;
  SettingsWatch watch;
  REQUIRE(watch.Observe({.hovered = true}) == Change::kToggleHover);
  REQUIRE(watch.Observe({.hovered = true, .checked = true}) == Change::kShow);
  // Opening is a transition: the pointer still on the control is reported again.
  CHECK(watch.Observe({.hovered = true, .checked = true}) == Change::kToggleHover);

  // Cross the dimmer and back twice; each crossing is reported and clears the hover.
  for (int crossing = 0; crossing < 2; ++crossing) {
    CHECK(watch.Observe({.checked = true, .dimmer_hovered = true}) == Change::kDimmerHover);
    CHECK(watch.Observe({.checked = true, .dimmer_hovered = true}) == Change::kNone);
    CHECK(watch.Observe({.hovered = true, .checked = true}) == Change::kToggleHover);
  }
  CHECK(watch.Observe({.checked = true, .dimmer_hovered = true}) == Change::kDimmerHover);
  CHECK(watch.Observe({}) == Change::kRetire);

  SettingsWatch closing;
  REQUIRE(closing.Observe({.hovered = true}) == Change::kToggleHover);
  REQUIRE(closing.Observe({.hovered = true, .checked = true}) == Change::kShow);
  CHECK(closing.Observe({.hovered = true}) == Change::kRetire);
}

TEST_CASE("Settings reports native hit targets once per view") {
  SettingsWatch watch;
  using Change = SettingsWatch::Change;
  CHECK(watch.Observe({.hovered = true}) == Change::kToggleHover);
  CHECK(watch.Observe({.hovered = true}) == Change::kNone);
  REQUIRE(watch.Observe({.hovered = true, .checked = true}) == Change::kShow);
  CHECK(watch.Observe({.checked = true, .dimmer_hovered = true}) == Change::kDimmerHover);
  CHECK(watch.Observe({.checked = true, .dimmer_hovered = true}) == Change::kNone);
  CHECK(watch.Observe({.hovered = true, .checked = true}) == Change::kToggleHover);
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

TEST_CASE("the Settings control lasts only while automatic Stats does") {
  ConnectionPanelWatch watch;
  watch.SetSettings(true);
  CHECK_FALSE(watch.Settings());
  watch.SetAutomatic(true);
  watch.SetSettings(true);
  CHECK(watch.Settings());
  // Leaving the field ends the opt-in, Settings included.
  REQUIRE(watch.Tick(true, 1));
  static_cast<void>(watch.Begin());
  static_cast<void>(watch.Tick(false, 2));
  CHECK_FALSE(watch.Automatic());
  CHECK_FALSE(watch.Settings());
  watch.SetAutomatic(true);
  CHECK_FALSE(watch.Settings());
}

TEST_CASE("Settings actions need a separate opt-in for this automatic Stats session") {
  ConnectionPanelWatch watch;
  watch.SetSettings(true, true);
  CHECK_FALSE(watch.Actions());
  watch.SetAutomatic(true);
  watch.SetSettings(true);
  CHECK_FALSE(watch.Actions());
  watch.SetSettings(true, true);
  CHECK(watch.Actions());
  CHECK(watch.Settings());
  watch.SetSettings(true);
  CHECK_FALSE(watch.Actions());
  watch.SetSettings(false, true);
  CHECK_FALSE(watch.Actions());
  watch.SetSettings(true, true);
  watch.SetAutomatic(false);
  CHECK_FALSE(watch.Actions());
  watch.SetAutomatic(true);
  CHECK_FALSE(watch.Actions());
}

TEST_CASE("private Settings buttons show only the current choices") {
  using enum SettingsAction;
  ActionView view;
  CHECK_FALSE(view.Shows(kConnect));
  CHECK_FALSE(view.Shows(kDisconnect));
  CHECK_FALSE(view.Shows(kYes));
  CHECK_FALSE(view.Shows(kNo));
  view.connect = true;
  CHECK(view.Shows(kConnect));
  CHECK_FALSE(view.Shows(kReconnect));
  view.reconnect = true;
  CHECK_FALSE(view.Shows(kConnect));
  CHECK_FALSE(view.Shows(kReconnect));
  view.connect = false;
  view.disconnect = true;
  CHECK(view.Shows(kReconnect));
  CHECK(view.Shows(kDisconnect));
  view.confirm_disconnect = true;
  CHECK_FALSE(view.Shows(kReconnect));
  CHECK_FALSE(view.Shows(kDisconnect));
  CHECK(view.Shows(kYes));
  CHECK(view.Shows(kNo));
  view.connect = true;
  view.reconnect = false;
  CHECK_FALSE(view.Shows(kConnect));
}

TEST_CASE("Settings waits for an explicit answer to the whole binding offer") {
  using enum SettingsAction;
  ActionView view;
  view.connect = true;
  CHECK(view.Valid());
  CHECK_FALSE(view.NeedsRefresh());
  CHECK(view.Shows(kConnect));
  CHECK_FALSE(view.Shows(kYes));

  view.connect = false;
  view.cancel_bind = true;
  view.message = u"Connecting. No to cancel.";
  CHECK(view.Valid());
  CHECK(view.NeedsRefresh());
  CHECK_FALSE(view.Shows(kYes));
  CHECK(view.Shows(kNo));
  CHECK_FALSE(view.Shows(kConnect));

  view.cancel_bind = false;
  view.confirm_bind = true;
  view.message = u"Bind this character?";
  view.offer = u"Seed 33583080539547898152\nSlot Vein\n0 checks";
  CHECK(view.Valid());
  CHECK(view.NeedsRefresh());
  CHECK(view.Shows(kYes));
  CHECK(view.Shows(kNo));
  CHECK_FALSE(view.Shows(kConnect));
  CHECK_FALSE(view.Shows(kReconnect));
  CHECK_FALSE(view.Shows(kDisconnect));

  CHECK(view.OfferFits(1400, 280));
  CHECK_FALSE(view.OfferFits(1401, 280));
  CHECK_FALSE(view.OfferFits(1400, 281));
  CHECK_FALSE(view.OfferFits(0, 1));
  CHECK_FALSE(view.OfferFits(1, 0));
  CHECK_FALSE(view.OfferFits(std::numeric_limits<float>::quiet_NaN(), 100));

  SUBCASE("no question") { view.message.clear(); }
  SUBCASE("truncated question") { view.message.at(2) = 0; }
  SUBCASE("a confirmation without its description") { view.offer.clear(); }
  SUBCASE("a description without confirmation") { view.confirm_bind = false; }
  SUBCASE("waiting and confirming") { view.cancel_bind = true; }
  SUBCASE("embedded NUL would hide part of the description") { view.offer.at(5) = 0; }
  SUBCASE("mixed with Connect") { view.connect = true; }
  SUBCASE("mixed with Reconnect") { view.reconnect = true; }
  SUBCASE("mixed with Disconnect") { view.disconnect = true; }
  SUBCASE("mixed with a disconnect confirmation") { view.confirm_disconnect = true; }
  CHECK_FALSE(view.Valid());
  CHECK_FALSE(view.OfferFits(1200, 200));
  CHECK_FALSE(view.Shows(kYes));
  CHECK_FALSE(view.Shows(kNo));
  CHECK_FALSE(view.Shows(kConnect));
}

}  // namespace cvap::cv
