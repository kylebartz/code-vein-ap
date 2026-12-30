// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/title.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "gml/mod.h"

#include "base/entry.h"
#include "base/error.h"
#include "cv/flow.h"
#include "cv/instance.h"
#include "cv/modules.h"
#include "cv/ui.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

UiTypes& Ui() {
  static auto& types = *new UiTypes;
  return types;
}

namespace {

// BP_TitleMenuUIComponent_C:Open opens WDT_TitleBG_C, the title's background with its version bar,
// as this top menu (cooked bytecode, Steam 1.53.93354; research/connection-ui.md).
constexpr std::u16string_view kBackgroundMenu = u"TitleMenuBGTop";
// The bar's "Application Ver." text in WDT_TitleBG_C: the label takes its font and color.
constexpr std::string_view kStyleSource = "RomVersion";
// The background's widget tree has about 75 widgets (its cooked package): a bound on the walk.
constexpr int kMaxWidgets = 256;
// Lower left, above the version bar: the bar's row and its dividers take the bottom 110 units of
// the background canvas's 1920 by 1080 (seen in game, Steam 1.53.93354).
constexpr AnchorData kPlacement{.left = 64,
                                .top = -124,
                                .right = 0,
                                .bottom = 0,
                                .minimum_x = 0,
                                .minimum_y = 1,
                                .maximum_x = 0,
                                .maximum_y = 1,
                                .alignment_x = 0,
                                .alignment_y = 1};
constexpr std::chrono::seconds kRemoveTimeout{2};

// This load's label: set before the game thread starts, then used on it only.
struct Label {
  std::u16string text;
  std::optional<ue::FName> menu_name;
  // Made once per load of the DLL and kept for the process (ue::FText): one reference.
  std::optional<ue::FText> game_text;
  TitleLabelWatch watch;
};

Label& State() {
  static auto& label = *new Label;
  return label;
}

// The background menu's canvas (under its root scale box), or an empty handle while the menu
// isn't open.
[[nodiscard]] Result<ue::Object> FindCanvas(ue::GameThread game_thread) {
  const UiTypes& types = Ui();
  if (const auto ready = types.group.Ready(); !ready) return std::unexpected(ready.error());
  const Result<ue::Object> instance = GameInstance(game_thread);
  if (!instance || !*instance) return instance;
  const ue::Object manager = types.ui_helper.get_ui_manager.Call(game_thread, *instance);
  if (!types.ui_manager.Is(manager)) return ue::Object();

  Label& label = State();
  if (!label.menu_name) {
    const Result<ue::FName> name = StringToName(game_thread, kBackgroundMenu);
    if (!name) return std::unexpected(name.error());
    label.menu_name = *name;
  }
  const ue::Object menu = types.ui_manager.get_menu.Call(game_thread, manager, *label.menu_name);
  if (!types.user_widget.Is(menu)) return ue::Object();
  const ue::Object tree = types.user_widget.widget_tree.Read(menu);
  if (!types.widget_tree.Is(tree)) return ue::Object();
  const ue::Object root = types.widget_tree.root_widget.Read(tree);
  const ue::Object canvas = FindWidget(game_thread, root, kMaxWidgets,
                                       [&](ue::Object widget) { return types.canvas.Is(widget); });
  if (!canvas) return Fail(std::format("the title background {} has no canvas", ue::Path(menu)));
  return canvas;
}

// Removes the text blocks placed directly on the canvas: only the label is (the cooked
// background has none there), so a label a previous load left behind goes too.
int RemoveLabels(ue::GameThread game_thread, ue::Object canvas) {
  const UiTypes& types = Ui();
  int removed = 0;
  for (int32_t i = types.panel.get_children_count.Call(game_thread, canvas) - 1; i >= 0; --i) {
    const ue::Object child = types.panel.get_child_at.Call(game_thread, canvas, i);
    if (!types.text_block.Is(child)) continue;
    types.widget.remove_from_parent.Call(game_thread, child);
    ++removed;
  }
  return removed;
}

// The version bar's label, found by name in the canvas's widgets; empty if absent.
ue::Object FindStyleSource(ue::GameThread game_thread, ue::Object canvas) {
  const UiTypes& types = Ui();
  return FindWidget(game_thread, canvas, kMaxWidgets, [&](ue::Object widget) {
    return types.text_block.Is(widget) && ue::ObjectName(widget) == kStyleSource;
  });
}

// Mounts the label on the canvas, styled as the version bar's label when it is there.
[[nodiscard]] Result<void> AddLabel(ue::GameThread game_thread, ue::Object canvas) {
  const UiTypes& types = Ui();
  Label& label = State();
  if (!label.game_text) {
    const Result<ue::FText> text = StringToText(game_thread, label.text);
    if (!text) return std::unexpected(text.error());
    label.game_text = *text;
  }
  const ue::Object block = types.statics.spawn_object.Call(
      game_thread, ue::Class(types.text_block.Type().Address()), ue::Outer(canvas));
  if (!types.text_block.Is(block)) return Fail("the title label's text block wasn't created");

  types.text_block.set_text.Call(game_thread, block, *label.game_text);
  if (const ue::Object style = FindStyleSource(game_thread, canvas); style) {
    types.text_block.set_font.Call(game_thread, block, types.text_block.font.Read(style));
    types.text_block.set_color.Call(game_thread, block, types.text_block.color.Read(style));
  } else {
    gml::mod::CurrentHost().Error("title label: no {} to take its style from", kStyleSource);
  }

  const ue::Object slot = types.canvas.add_child_to_canvas.Call(game_thread, canvas, block);
  if (!types.canvas_slot.Is(slot)) return Fail("the title label has no canvas slot");
  types.canvas_slot.set_layout.Call(game_thread, slot, kPlacement);
  types.canvas_slot.set_auto_size.Call(game_thread, slot, true);
  return {};
}

// One queued attempt: mounts the label, or finds the menu not open yet.
void Mount(ue::GameThread game_thread) {
  Label& label = State();
  if (!label.watch.Begin()) return;  // queued before the removal: it stays removed
  const Result<ue::Object> canvas = FindCanvas(game_thread);
  if (canvas && !*canvas) {
    label.watch.NotReady(ue::TickCount());
    return;
  }
  label.watch.Attempted();
  entry::Run("title label", [&]() -> Result<void> {
    if (!canvas) return std::unexpected(canvas.error());
    const int replaced = RemoveLabels(game_thread, *canvas);
    if (const Result<void> added = AddLabel(game_thread, *canvas); !added) return added;
    gml::mod::CurrentHost().Info("title label shown on {} (replaced {})", ue::Path(*canvas),
                                 replaced);
    return {};
  });
}

}  // namespace

bool TitleLabelWatch::Tick(bool at_title, uint64_t tick) {
  if (!at_title) {
    done_ = false;
    next_ = 0;
  }
  if (stopped_ || !at_title || done_ || pending_ || tick < next_) return false;
  pending_ = true;
  return true;
}

bool TitleLabelWatch::Begin() const { return !stopped_; }

void TitleLabelWatch::Attempted() {
  pending_ = false;
  done_ = true;
}

void TitleLabelWatch::NotReady(uint64_t tick) {
  pending_ = false;
  next_ = tick + kRetryTicks;
}

void TitleLabelWatch::Stop() { stopped_ = true; }

ue::Declarations& TitleDeclarations() { return Ui().group; }

void OnTitleTick(ue::GameThread game_thread) {
  if (!Ui().group.Ready()) return;  // logged at the first tick
  Label& label = State();
  if (!label.watch.Tick(AtTitle(game_thread), ue::TickCount())) return;
  const Result<void> queued = ue::QueueOnGameThread("title: label", [](ue::GameThread thread) {
    Mount(thread);
    return ue::Step::kDone;
  });
  if (!queued) label.watch.NotReady(ue::TickCount());  // the queue is closing
}

void SetTitleLabel(std::u16string text) { State().text = std::move(text); }

void RemoveTitleLabel() {
  if (!ue::Ticked()) return;
  const Result<void> ran = ue::RunOnGameThread(
      [](ue::GameThread game_thread) {
        Label& label = State();
        label.watch.Stop();
        // The declarations FindCanvas needs (the names only while the menu's name isn't cached):
        // their failures were logged at the first tick, and without them no label was mounted.
        if (!Ui().group.Ready() || !InstanceDeclarations().Ready() ||
            (!label.menu_name && !NameDeclarations().Ready())) {
          return;
        }
        const Result<ue::Object> canvas = FindCanvas(game_thread);
        if (!canvas) {
          gml::mod::CurrentHost().Error("title label: not removed: {}", canvas.error().message);
          return;
        }
        if (!*canvas) return;  // no title menu open: nothing to remove
        const int removed = RemoveLabels(game_thread, *canvas);
        if (removed > 0) gml::mod::CurrentHost().Info("title label removed");
      },
      kRemoveTimeout);
  if (!ran) gml::mod::CurrentHost().Error("title label: not removed: {}", ran.error().message);
}

}  // namespace cvap::cv
