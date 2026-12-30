// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/connection_panel.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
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
namespace {

// Steam 1.53.93354, cooked BP_PlayerIndicatorUIComponent and WDT_FieldMenu
// (research/connection-ui.md, "Field menu panel"). Target only the active top-level
// field menu. Keep its native selection, action routing and Close prompt untouched.
constexpr std::u16string_view kMenu = u"FieldMenu";
constexpr std::string_view kOwner = "WDT_FieldMenu_C";
constexpr std::string_view kStyle = "FieldName";
constexpr std::size_t kSearchLimit = 256;
// At 90 the tutorial camera glyph touched the border (Steam, Field menu panel).
constexpr AnchorData kPlacement{.left = -236,
                                .top = 110,
                                .right = 680,
                                .bottom = 144,
                                .minimum_x = 1,
                                .maximum_x = 1,
                                .alignment_x = 1};

// If shutdown timed out while the game was paused, the next load must remove
// our passive border before mounting anything. No callback lives in the widget.
struct MountedPanel {
  ue::Object border;
  int index = -1;
  ue::Object tree;
  int tree_index = -1;
};

MountedPanel& Mounted() {
  if (auto* saved = gml::mod::CurrentHost().State<MountedPanel>("cvap.connection-panel.v1")) {
    return *saved;
  }
  static MountedPanel local;
  return local;
}

struct Panel {
  ConnectionPanelWatch watch;
  std::optional<ue::FName> name;
  std::map<std::u16string, ue::FText> captions;
  std::optional<PanelCaption> shown;
};

Panel& State() {
  static auto& panel = *new Panel;
  return panel;
}

ue::Object LiveBorder(ue::GameThread thread) {
  const auto& panel = Mounted();
  if (!panel.border) return {};
  const auto border = ue::StillAt(thread, panel.index, panel.border);
  const auto tree = ue::StillAt(thread, panel.tree_index, panel.tree);
  if (!border || !tree || !Ui().border.Is(border) || ue::Outer(border) != tree) return {};
  return border;
}

void Remove(ue::GameThread thread) {
  const auto border = LiveBorder(thread);
  State().shown.reset();
  if (border) Ui().widget.remove_from_parent.Call(thread, border);
  Mounted() = {};
}

[[nodiscard]] Result<ue::Object> FieldTree(ue::GameThread thread) {
  const auto& ui = Ui();
  if (!InField(thread) || !RequireOfflineField(thread)) return ue::Object{};
  const auto instance = GameInstance(thread);
  if (!instance || !*instance) return instance;
  const auto manager = ui.ui_helper.get_ui_manager.Call(thread, *instance);
  if (!ui.ui_manager.Is(manager)) return ue::Object{};

  Panel& panel = State();
  if (!panel.name) {
    const auto name = StringToName(thread, kMenu);
    if (!name) return std::unexpected(name.error());
    panel.name = *name;
  }
  const auto menu = ui.ui_manager.get_menu.Call(thread, manager, *panel.name);
  if (!ui.menu.Is(menu) || ue::ClassName(menu) != kOwner || !ui.menu.is_active.Call(thread, menu) ||
      !ui.menu.is_open.Call(thread, menu) || ui.menu.is_closing.Call(thread, menu)) {
    return ue::Object{};
  }
  const auto tree = ui.user_widget.widget_tree.Read(menu);
  return ui.widget_tree.Is(tree) ? tree : ue::Object{};
}

// ue::FText retains one reference per conversion until process exit. Reuse
// equal captions even across characters and cap allocations per DLL load.
[[nodiscard]] Result<ue::FText> Caption(ue::GameThread thread, const std::u16string& caption) {
  auto& captions = State().captions;
  const auto found = captions.find(caption);
  if (found != captions.end()) return found->second;
  if (captions.size() >= 128) return Fail("connection panel text limit reached");
  const auto text = StringToText(thread, caption);
  if (text) captions.emplace(caption, *text);
  return text;
}

[[nodiscard]] Result<ue::Object> MakeCard(ue::GameThread thread, ue::Object tree, ue::Object style,
                                          const ue::FText& text) {
  const auto& ui = Ui();
  const auto spawn = [&](const ue::Bind& type) {
    return ui.statics.spawn_object.Call(thread, ue::Class(type.Type().Address()), tree);
  };
  const auto border = spawn(ui.border);
  const auto scale = spawn(ui.scale);
  const auto block = spawn(ui.text_block);
  if (!ui.border.Is(border) || !ui.scale.Is(scale) || !ui.text_block.Is(block)) {
    return Fail("could not create the connection panel widgets");
  }

  ui.visibility.set_visibility.Call(thread, border, SlateVisibility::kHitTestInvisible);
  ui.border.set_brush_color.Call(
      thread, border, LinearColor{.red = 0.012F, .green = 0.012F, .blue = 0.014F, .alpha = 0.92F});
  ui.border.set_padding.Call(thread, border,
                             Margin{.left = 20, .top = 10, .right = 20, .bottom = 10});
  ui.scale.set_stretch.Call(thread, scale, Stretch::kScaleToFit);
  ui.scale.set_stretch_direction.Call(thread, scale, StretchDirection::kDownOnly);
  ui.text_block.set_font.Call(thread, block, ui.text_block.font.Read(style));
  ui.text_block.set_color.Call(thread, block, ui.text_block.color.Read(style));
  ui.text_block.set_text.Call(thread, block, text);

  if (!ui.content.add_child.Call(thread, scale, block) ||
      !ui.content.add_child.Call(thread, border, scale)) {
    return Fail("could not assemble the connection panel");
  }
  return border;
}

[[nodiscard]] Result<void> Mount(ue::GameThread thread, ue::Object tree, ReadPanelText read) {
  const auto& ui = Ui();
  const auto root = ui.widget_tree.root_widget.Read(tree);
  const auto canvas = FindWidget(thread, root, kSearchLimit,
                                 [&](ue::Object widget) { return ui.canvas.Is(widget); });
  if (!canvas) return Fail("field menu canvas missing");
  const auto style = FindWidget(thread, canvas, kSearchLimit, [&](ue::Object widget) {
    return ui.text_block.Is(widget) && ue::ObjectName(widget) == kStyle;
  });
  if (!style) return Fail("field menu style missing");

  auto shown = read(thread);
  const auto text = Caption(thread, shown.text);
  if (!text) return std::unexpected(text.error());
  const auto card = MakeCard(thread, tree, style, *text);
  if (!card) return std::unexpected(card.error());
  const auto current = FieldTree(thread);
  if (!current) return std::unexpected(current.error());
  if (*current != tree || !shown.held(thread) || (shown.current && !shown.current(thread))) {
    return {};
  }

  if (State().watch.Stopping()) return {};
  Mounted() = {.border = *card,
               .index = ue::ObjectIndex(*card),
               .tree = tree,
               .tree_index = ue::ObjectIndex(tree)};
  State().shown = std::move(shown);
  const auto slot = ui.canvas.add_child_to_canvas.Call(thread, canvas, *card);
  if (!ui.canvas_slot.Is(slot)) return Fail("connection panel canvas slot missing");
  ui.canvas_slot.set_layout.Call(thread, slot, kPlacement);
  return {};
}

[[nodiscard]] Result<void> Inspect(ue::GameThread thread, ReadPanelText read) {
  const auto tree = FieldTree(thread);
  if (!tree) return std::unexpected(tree.error());
  const auto border = LiveBorder(thread);
  const auto& shown = State().shown;
  if (*tree && border && ue::Outer(border) == *tree && shown) {
    if (shown->held(thread)) return {};
    // Discard an invalid snapshot before doing anything with the new character.
    Remove(thread);
    return {};
  }
  Remove(thread);
  if (!*tree) return {};
  return Mount(thread, *tree, read);
}

}  // namespace

bool ConnectionPanelWatch::Tick(bool in_field, uint64_t tick) {
  if (stopped_) return false;
  if (Stopping()) return !std::exchange(pending_, true);
  if (in_field_ && !in_field) leaving_ = true;
  in_field_ = in_field;
  if (pending_ || (!leaving_ && (!in_field || tick < next_))) return false;
  pending_ = true;
  next_ = tick + 6;
  return true;
}

ConnectionPanelWatch::Work ConnectionPanelWatch::Begin() {
  pending_ = false;
  if (stopped_) return Work::kSkip;
  if (Stopping()) {
    Stop();
    return Work::kRemove;
  }
  if (std::exchange(leaving_, false)) {
    next_ = 0;
    return Work::kRemove;
  }
  return Work::kInspect;
}

void ConnectionPanelWatch::Stop() { stopped_ = true; }

void OnConnectionPanelTick(ue::GameThread game_thread, ReadPanelText read) {
  auto& watch = State().watch;
  if (!Ui().group.Ready() || !Ui().panel_group.Ready() ||
      !watch.Tick(InField(game_thread), ue::TickCount())) {
    return;
  }
  const auto queued = ue::QueueOnGameThread("connection panel", [read](ue::GameThread thread) {
    auto& pending = State().watch;
    const auto work = pending.Begin();
    using Work = ConnectionPanelWatch::Work;
    if (work == Work::kRemove) Remove(thread);
    if (work == Work::kInspect &&
        !entry::Run("connection panel", [&] { return Inspect(thread, read); })) {
      pending.Stop();
      Remove(thread);
    }
    return ue::Step::kDone;
  });
  if (!queued) watch.Stop();
}

void RemoveConnectionPanel() {
  // A timed-out command can be abandoned. A resumed tick or queued inspection
  // must still remove the old panel, even if shutdown is waiting on another job.
  State().watch.RequestStop();
  if (!ue::Ticked()) return;
  const auto ran = ue::RunOnGameThread(
      [](ue::GameThread thread) {
        State().watch.Stop();
        if (Ui().group.Ready() && Ui().panel_group.Ready()) Remove(thread);
      },
      std::chrono::seconds(2));
  if (!ran) gml::mod::CurrentHost().Error("connection panel: {}", ran.error().message);
}

}  // namespace cvap::cv
