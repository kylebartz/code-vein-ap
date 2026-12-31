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
#ifdef CVAP_DEV
#include "cv/inventory_cursor.h"
#endif
#include "cv/modules.h"
#include "cv/ui.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {
namespace {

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

ue::Object LiveBorder(ue::GameThread thread) {
  const auto& panel = Mounted();
  if (!panel.border) return {};
  const auto border = ue::StillAt(thread, panel.index, panel.border);
  const auto tree = ue::StillAt(thread, panel.tree_index, panel.tree);
  if (!border || !tree || !Ui().widget.Is(border) || ue::ClassName(border) != "Border" ||
      !Ui().widget_tree.Is(tree) || ue::Outer(border) != tree) {
    return {};
  }
  return border;
}

}  // namespace

void RemovePriorConnectionPanel(ue::GameThread game_thread) {
  if (!Ui().group.Ready()) return;
  if (const auto border = LiveBorder(game_thread)) {
    Ui().widget.remove_from_parent.Call(game_thread, border);
  }
  Mounted() = {};
}

#ifdef CVAP_DEV
namespace {
// Steam 1.53.93354, cooked BP_PlayerIndicatorUIComponent and WDT_FieldMenu
// (research/connection-ui.md, "Field menu panel"). Target only the active top-level
// field menu. Keep its native selection, action routing and Close prompt untouched.
constexpr std::u16string_view kMenu = u"FieldMenu";
constexpr std::string_view kStyle = "FieldName";
constexpr std::size_t kSearchLimit = 256;
// The cooked 1920x1080 canvas reserves through y=912 for Switch Display.
// Inset the card below it at y=924 (research/connection-ui.md, "Stats preview").
constexpr Margin kPadding{.left = 20, .top = 4, .right = 20, .bottom = 4};
constexpr AnchorData kPlacement{.left = -146,
                                .top = -72,
                                .right = 680,
                                .bottom = 84,
                                .minimum_x = 1,
                                .minimum_y = 1,
                                .maximum_x = 1,
                                .maximum_y = 1,
                                .alignment_x = 1,
                                .alignment_y = 1};

struct PointerTypes {
  // Dev-only snapshots, Steam SDK Engine.Controller and Extensions.BaseInputController.
  // Missing diagnostic members must not disable title rendering or Stats.
  ue::Declarations group{"controller pointer"};
  ue::Bind input{group, "BaseInputController"};
  ue::StaticFunction<ue::Object(ue::Object)> get_input{
      input, "GetInputController", {"WorldContext"}};
  ue::Bind controller{group, "Controller"};
  ue::MemberFunction<bool()> look_ignored{controller, "IsLookInputIgnored", {}};
  ue::Bind player_controller{group, "PlayerController"};
  ue::Field<bool> show_cursor{player_controller, "bShowMouseCursor"};
};

PointerTypes& Pointer() {
  static auto& types = *new PointerTypes;
  return types;
}

struct Panel {
  ConnectionPanelWatch watch;
  ReadPanelText read = nullptr;
  StatsOwner owner;
  std::optional<ue::FName> name;
  std::map<std::u16string, ue::FText> captions;
  std::optional<PanelCaption> shown;
};

Panel& State() {
  static auto& panel = *new Panel;
  return panel;
}

// Retain only the obligation to put back a change we made. A new DLL can finish
// this if the shutdown callback timed out while the game thread was paused.
InventoryCursorState* CursorState() {
  static auto* const kSaved =
      gml::mod::CurrentHost().State<InventoryCursorState>("cvap.inventory-cursor.v1");
  return kSaved;
}

[[nodiscard]] Result<void> ClearCursor(ue::GameThread thread) {
  if (auto* saved = CursorState(); saved != nullptr) return saved->Update(thread, {});
  return {};
}

void Remove(ue::GameThread thread) {
  State().shown.reset();
  State().owner = {};
  RemovePriorConnectionPanel(thread);
}

bool OpenStatsMenu(ue::GameThread thread, ue::Object menu) {
  const auto& type = Ui().menu;
  return type.Is(menu) && ue::ClassName(menu) == kFieldMenu && type.is_active.Call(thread, menu) &&
         type.is_open.Call(thread, menu) && type.is_visible.Call(thread, menu) &&
         type.is_top.Call(thread, menu) && !type.is_closing.Call(thread, menu) &&
         !type.is_opening.Call(thread, menu) && !type.is_returning.Call(thread, menu);
}

}  // namespace

Result<ue::Object> FieldMenu(ue::GameThread thread, MenuRead purpose) {
  const auto& ui = Ui();
  if (const auto offline = RequireOfflineField(thread); !offline) {
    return std::unexpected(offline.error());
  }
  const auto instance = GameInstance(thread);
  if (!instance) return std::unexpected(instance.error());
  if (!ue::LiveObject(thread, instance->Address()) || ue::IsTemplate(*instance)) {
    if (purpose == MenuRead::kPreview) return ue::Object{};
    return Fail("no game instance for field menu");
  }
  const auto manager = ui.ui_helper.get_ui_manager.Call(thread, *instance);
  if (!ue::LiveObject(thread, manager.Address()) || ue::IsTemplate(manager) ||
      !ui.ui_manager.Is(manager)) {
    if (purpose == MenuRead::kPreview) return ue::Object{};
    return Fail("field menu manager unavailable");
  }

  Panel& panel = State();
  if (!panel.name) {
    const auto name = StringToName(thread, kMenu);
    if (!name) return std::unexpected(name.error());
    panel.name = *name;
  }
  const auto menu = ui.ui_manager.get_menu.Call(thread, manager, *panel.name);
  if (menu && (!ue::LiveObject(thread, menu.Address()) || ue::IsTemplate(menu) ||
               !ui.menu.Is(menu) || ue::ClassName(menu) != kFieldMenu)) {
    if (purpose == MenuRead::kPreview) return ue::Object{};
    return Fail("unexpected field menu owner");
  }
  return menu;
}

namespace {

[[nodiscard]] Result<StatsOwner> Selection(ue::GameThread thread) {
  const auto& ui = Ui();
  if (!InField(thread)) {
    if (State().watch.Automatic()) RestoreInventoryCursor(thread);
    return StatsOwner{};
  }
  const auto found = FieldMenu(thread, MenuRead::kPreview);
  if (!found) return std::unexpected(found.error());
  const auto menu = *found;
  const bool open = OpenStatsMenu(thread, menu);
  // Follow the whole inventory before checking the tab or the caption's viewport.
  // A one-shot preview and the read-only command never opt into this behavior.
  if (State().watch.Automatic()) {
    auto* saved = CursorState();
    if (saved == nullptr) return Fail("inventory cursor reload storage unavailable");
    const auto cursor = State().watch.FollowInventory(thread, *saved, open ? menu : ue::Object{});
    if (!cursor) return std::unexpected(cursor.error());
    if (!*cursor) return StatsOwner{};
  }
  if (!open) return StatsOwner{};
  const auto size = ui.layout.get_viewport_size.Call(thread, menu);
  if (size.x != 3840 || size.y != 2160 || ui.layout.get_viewport_scale.Call(thread, menu) != 2) {
    return StatsOwner{};
  }
  const auto tree = ui.user_widget.widget_tree.Read(menu);
  const auto selected = ui.menu.get_selected_menu_piece.Call(thread, menu);
  // Steam cooked SelectFocusSlot passes this widget to SetSelectedMenuPiece.
  if (!ui.widget_tree.Is(tree) || !ui.piece.Is(selected) || ue::Outer(selected) != tree ||
      ue::ClassName(selected) != "WDT_FieldMenuMainItem_C" ||
      ue::ObjectName(selected) != "FieldMenu02_Status") {
    return StatsOwner{};
  }
  return StatsOwner{.tree = tree, .selected = selected};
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

// Tint the border only. The native FieldName font and foreground stay intact.
LinearColor Background(PanelTint tint) {
  switch (tint) {
    case PanelTint::kGreen:
      return {.red = 0.013F, .green = 0.14F, .blue = 0.068F, .alpha = 0.96F};
    case PanelTint::kYellow:
      return {.red = 0.18F, .green = 0.125F, .blue = 0.008F, .alpha = 0.96F};
    case PanelTint::kRed:
      return {.red = 0.23F, .green = 0.018F, .blue = 0.022F, .alpha = 0.96F};
    case PanelTint::kNeutral:
      return {.red = 0.025F, .green = 0.025F, .blue = 0.03F, .alpha = 0.96F};
  }
  return {};
}

[[nodiscard]] Result<ue::Object> MakeCard(ue::GameThread thread, ue::Object tree, ue::Object style,
                                          const ue::FText& text, PanelTint tint) {
  const auto& ui = Ui();
  const auto spawn = [&](const ue::Bind& type) {
    return ui.statics.spawn_object.Call(thread, ue::Class(type.Type().Address()), tree);
  };
  const auto border = spawn(ui.border);
  const auto block = spawn(ui.text_block);
  if (!ui.border.Is(border) || !ui.text_block.Is(block)) {
    return Fail("could not create the connection panel widgets");
  }

  ui.visibility.set_visibility.Call(thread, border, SlateVisibility::kHidden);
  ui.border.set_brush_color.Call(thread, border, Background(tint));
  ui.border.set_padding.Call(thread, border, kPadding);
  ui.text_block.set_font.Call(thread, block, ui.text_block.font.Read(style));
  ui.text_block.set_color.Call(thread, block, ui.text_block.color.Read(style));
  ui.text_block.set_text.Call(thread, block, text);

  if (!ui.content.add_child.Call(thread, border, block)) {
    return Fail("could not assemble the connection panel");
  }
  return border;
}

[[nodiscard]] Result<bool> Current(ue::GameThread thread, StatsOwner owner,
                                   const PanelCaption& shown) {
  const auto now = Selection(thread);
  if (!now) return std::unexpected(now.error());
  return now->tree && *now == owner && LiveBorder(thread) && shown.held(thread);
}

// Record the border before adding it so even a failed fit check can remove it.
[[nodiscard]] Result<void> InsertHiddenCard(ue::GameThread thread, StatsOwner owner,
                                            ue::Object canvas, ue::Object card) {
  const auto& ui = Ui();
  const auto tree = owner.tree;
  if (State().watch.Stopping()) return Fail("preview stopping");
  Mounted() = {.border = card,
               .index = ue::ObjectIndex(card),
               .tree = tree,
               .tree_index = ue::ObjectIndex(tree)};

  const auto slot = ui.canvas.add_child_to_canvas.Call(thread, canvas, card);
  if (!ui.canvas_slot.Is(slot)) return Fail("connection panel canvas slot missing");
  ui.canvas_slot.set_layout.Call(thread, slot, kPlacement);

  ui.visibility.force_layout_prepass.Call(thread, card);
  const auto measured = ui.visibility.get_desired_size.Call(thread, card);
  const auto viewport = ui.layout.get_viewport_size.Call(thread, owner.selected);
  const auto scale = ui.layout.get_viewport_scale.Call(thread, owner.selected);
  if (!PreviewFits(viewport.x, viewport.y, scale, measured.x, measured.y)) {
    return Fail("Stats preview does not fit");
  }
  return {};
}

// The effective Steam WDT_FieldMenu trees have a single child at both levels
// above the design canvas (research/connection-ui.md, "Stats preview").
ue::Object StatsCanvas(ue::GameThread thread, ue::Object tree) {
  const auto& ui = Ui();
  const auto child = [&](ue::Object parent, const ue::Bind& type, std::string_view name) {
    if (!ui.panel.Is(parent) || ue::Outer(parent) != tree || ue::ClassOf(parent) != type.Type() ||
        ue::ObjectName(parent) != name || ui.panel.get_children_count.Call(thread, parent) != 1) {
      return ue::Object{};
    }
    return ui.panel.get_child_at.Call(thread, parent, 0);
  };
  const auto root = ui.widget_tree.root_widget.Read(tree);
  const auto box = child(root, ui.scale_box, "ScaleBox_1");
  const auto canvas = child(box, ui.size_box, "SizeBox_0");
  if (!ui.canvas.Is(canvas) || ue::Outer(canvas) != tree ||
      ue::ObjectName(canvas) != "CanvasPanel_0") {
    return {};
  }
  return canvas;
}

[[nodiscard]] Result<void> Mount(ue::GameThread thread, StatsOwner owner, ReadPanelText read) {
  const auto tree = owner.tree;
  const auto& ui = Ui();
  const auto canvas = StatsCanvas(thread, tree);
  if (!canvas) return Fail("field menu canvas missing");
  if (!FindWidget(thread, canvas, kSearchLimit,
                  [&](ue::Object widget) { return widget == owner.selected; })) {
    return Fail("Stats selection outside the field canvas");
  }

  const auto style = FindWidget(thread, canvas, kSearchLimit, [&](ue::Object widget) {
    return ui.text_block.Is(widget) && ue::ObjectName(widget) == kStyle;
  });
  if (!style) return Fail("field menu style missing");

  auto shown = read(thread);
  if (shown.text.empty() || !shown.current || !shown.held) {
    return Fail("verified character required");
  }
  const auto text = Caption(thread, shown.text);
  if (!text) return std::unexpected(text.error());
  const auto card = MakeCard(thread, tree, style, *text, shown.tint);
  if (!card) return std::unexpected(card.error());

  const auto inserted = InsertHiddenCard(thread, owner, canvas, *card);
  if (!inserted) return inserted;

  const auto current = Current(thread, owner, shown);
  if (!current) return std::unexpected(current.error());
  if (!*current || !shown.current(thread) || State().watch.Stopping()) {
    return Fail("Stats preview expired");
  }

  State().owner = owner;
  State().shown = std::move(shown);
  ui.visibility.set_visibility.Call(thread, *card, SlateVisibility::kHitTestInvisible);
  return {};
}

}  // namespace

Result<void> InventoryCursorState::Update(ue::GameThread thread, InventoryOwner next) {
  return Update(
      next, [thread](InventoryOwner owner) { return InventoryCursor(thread, owner.menu); },
      [thread](InventoryOwner owner, bool enabled) { return owner.ChangeCursor(thread, enabled); });
}

// The native manager owns the cursor count, timeouts and input mode. Only its
// current menu listener may request an exemption from auto-hide.
Result<bool> ConnectionPanelWatch::FollowInventory(ue::GameThread thread,
                                                   InventoryCursorState& cursor, ue::Object menu) {
  if (!automatic_ || Stopping() || cursor.Busy(thread)) return false;

  // A previous disable can write the flag and then fail readback. Finish
  // that cleanup before trusting a cached owner, even on the same menu.
  if (first_inventory_check_) {
    const auto cleared = cursor.Update(thread, {});
    if (!cleared) return std::unexpected(cleared.error());
    first_inventory_check_ = false;
  }

  InventoryOwner next;
  if (menu) {
    const auto top = OwnsInventoryInput(thread, menu);
    if (!top) return std::unexpected(top.error());
    if (*top) {
      next = {.menu = menu, .name = ue::NameOf(menu), .menu_index = ue::ObjectIndex(menu)};
    }
  }
  const auto changed = cursor.Update(thread, next);
  if (!changed) return std::unexpected(changed.error());
  return next.menu != ue::Object{};
}

void RestoreInventoryCursor(ue::GameThread game_thread) {
  entry::Run("restore inventory cursor", [&] { return ClearCursor(game_thread); });
}

ue::Declarations& PointerDeclarations() { return Pointer().group; }

Result<ControllerPointer> ReadControllerPointer(ue::GameThread thread) {
  const auto& ui = Pointer();
  if (const auto ready = ui.group.Ready(); !ready) return std::unexpected(ready.error());
  if (const auto safe = RequireOfflineField(thread); !safe) return std::unexpected(safe.error());
  const auto instance = GameInstance(thread);
  if (!instance) return std::unexpected(instance.error());
  if (!ue::LiveObject(thread, instance->Address()) || ue::IsTemplate(*instance)) {
    return Fail("no live game instance for input");
  }
  const auto input = ui.get_input.Call(thread, *instance);
  if (!ue::LiveObject(thread, input.Address()) || ue::IsTemplate(input) || !ui.input.Is(input) ||
      !ui.player_controller.Is(input) || !ui.controller.Is(input)) {
    return Fail("no live input controller");
  }
  return ControllerPointer{.show_cursor = ui.show_cursor.Read(input),
                           .ignore_look = ui.look_ignored.Call(thread, input)};
}

Result<std::optional<FieldPointer>> ReadFieldPointer(ue::GameThread thread) {
  const auto& ui = Ui();
  for (const auto* group : {&ui.group, &ui.panel_group, &ui.mouse_group}) {
    if (const auto ready = group->Ready(); !ready) return std::unexpected(ready.error());
  }
  const auto menu = FieldMenu(thread, MenuRead::kDiagnostic);
  if (!menu) return std::unexpected(menu.error());
  if (!*menu) return std::nullopt;
  if (!ui.mouse_widget.Is(*menu)) return Fail("field menu is not a widget");
  const auto cursor = InventoryCursor(thread, *menu);
  if (!cursor) return std::unexpected(cursor.error());
  const auto listener = OwnsInventoryInput(thread, *menu);
  if (!listener) return std::unexpected(listener.error());
  return FieldPointer{.settled = OpenStatsMenu(thread, *menu),
                      .enabled = ui.mouse_enabled.Call(thread, *menu),
                      .blocking = ui.mouse_blocking.Call(thread, *menu),
                      .always_show = *cursor,
                      .listener = *listener,
                      .hovered = ui.hovered.Call(thread, *menu)};
}

bool PreviewFits(float width, float height, float scale, float text_width, float text_height) {
  return width == 3840 && height == 2160 && scale == 2 &&
         text_width > kPadding.left + kPadding.right &&
         text_height > kPadding.top + kPadding.bottom && text_width <= kPlacement.right &&
         text_height <= kPlacement.bottom;
}

void SetPreviewReader(ReadPanelText read) { State().read = read; }

[[nodiscard]] static Result<void> PreviewAvailable() {
  auto& panel = State();
  if (!Ui().group.Ready() || !Ui().panel_group.Ready() || panel.read == nullptr ||
      panel.watch.Stopping()) {
    return Fail("Stats preview unavailable");
  }
  return {};
}

Result<void> SetAutomaticStats(ue::GameThread game_thread, bool enabled) {
  auto& panel = State();
  if (!enabled) {
    if (panel.watch.Automatic()) {
      panel.watch.SetAutomatic(false);
      if (panel.shown) Remove(game_thread);
    }
    return ClearCursor(game_thread);
  }
  if (const auto ready = PreviewAvailable(); !ready) return ready;
  if (const auto ready = InventoryCursorDeclarations().Ready(); !ready) return ready;
  if (CursorState() == nullptr) return Fail("inventory cursor reload storage unavailable");
  if (panel.shown && !panel.watch.Automatic()) return Fail("explicit Stats preview in use");
  if (!InField(game_thread)) return Fail("automatic Stats requires the Offline field");
  if (const auto quiet = RequireOfflineField(game_thread); !quiet) return quiet;
  panel.watch.SetAutomatic(true);
  return {};
}

Result<void> PreviewConnectionPanel(ue::GameThread game_thread) {
  auto& panel = State();
  if (const auto ready = PreviewAvailable(); !ready) return ready;
  if (panel.shown || panel.watch.Automatic()) return Fail("Stats preview already in use");
  const auto owner = Selection(game_thread);
  if (!owner) return std::unexpected(owner.error());
  if (!owner->tree) return Fail("open stable Offline Stats at 3840x2160 with 2x UI scale");
  const auto mounted = Mount(game_thread, *owner, panel.read);
  if (!mounted) Remove(game_thread);
  return mounted;
}

void ConnectionPanelWatch::SetAutomatic(bool enabled) {
  if (automatic_ == enabled) return;
  automatic_ = enabled;
  first_inventory_check_ = enabled;
  cancelled_ = pending_;
  candidate_ = {};
  suppressed_ = false;
  absent_ = false;
  next_ = 0;
  in_field_ = enabled;
}

bool ConnectionPanelWatch::ShouldMount(StatsOwner owner, uint64_t tick) {
  if (!automatic_ || Stopping()) return false;
  // Space actual observations even when a queued job ran late.
  next_ = tick + 6;
  if (suppressed_) {
    if (!owner.tree && absent_) suppressed_ = false;
    absent_ = !owner.tree;
    return false;
  }
  if (!owner.tree || owner != candidate_) {
    candidate_ = owner;
    return false;
  }
  candidate_ = {};
  suppressed_ = true;
  absent_ = false;
  return true;
}

bool ConnectionPanelWatch::PreviewTick(bool shown, bool in_field, uint64_t tick) {
  if (!shown && !automatic_) return false;
  // The command mounted in the field. Departure can precede the very first inspection.
  in_field_ = true;
  if (shown) next_ = 0;
  return Tick(in_field, tick);
}

bool ConnectionPanelWatch::Tick(bool in_field, uint64_t tick) {
  if (stopped_) return false;
  if (Stopping()) return !std::exchange(pending_, true);
  if (in_field_ && !in_field) {
    leaving_ = true;
    SetAutomatic(false);
  }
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
  const bool cancelled = std::exchange(cancelled_, false);
  if (std::exchange(leaving_, false)) {
    next_ = 0;
    return Work::kRemove;
  }
  return cancelled ? Work::kSkip : Work::kInspect;
}

void ConnectionPanelWatch::Stop() {
  RequestStop();
  SetAutomatic(false);
  stopped_ = true;
}

[[nodiscard]] static Result<void> Inspect(ue::GameThread thread) {
  auto& panel = State();
  if (panel.shown) {
    const auto current = Current(thread, panel.owner, *panel.shown);
    if (!current) return std::unexpected(current.error());
    if (!*current) Remove(thread);
    return {};
  }
  if (!panel.watch.Automatic()) return {};
  const auto owner = Selection(thread);
  if (!owner) return std::unexpected(owner.error());
  if (!panel.watch.ShouldMount(*owner, ue::TickCount())) return {};
  return Mount(thread, *owner, panel.read);
}

Result<void> ConnectionPanelWatch::RetryCleanup(InventoryCursorState& cursor, uint64_t tick) {
  if (automatic_ || !cursor.Changed() || cleanup_queued_ || tick < next_cleanup_) return {};
  next_cleanup_ = tick + 6;
  const auto queued =
      ue::QueueOnGameThread("inventory cursor", [this, &cursor](ue::GameThread thread) {
        cleanup_queued_ = false;
        if (!automatic_ && !cursor.Busy(thread)) {
          entry::Run("restore inventory cursor", [&] { return cursor.Update(thread, {}); });
        }
        return ue::Step::kDone;
      });
  cleanup_queued_ = queued.has_value();
  return queued;
}

void OnConnectionPanelTick(ue::GameThread game_thread) {
  auto& panel = State();
  if (auto* cursor = CursorState();
      cursor != nullptr && cursor->Changed() && !panel.watch.Automatic()) {
    entry::Run("queue inventory cursor cleanup",
               [&] { return panel.watch.RetryCleanup(*cursor, ue::TickCount()); });
  }
  const bool shown = panel.shown.has_value();
  if (!shown && !panel.watch.Automatic()) return;
  if (!panel.watch.PreviewTick(shown, InField(game_thread), ue::TickCount())) return;

  const auto queued = ue::QueueOnGameThread("connection panel", [](ue::GameThread thread) {
    auto& watch = State().watch;
    const auto work = watch.Begin();
    using Work = ConnectionPanelWatch::Work;
    if (work == Work::kRemove) {
      RestoreInventoryCursor(thread);
      Remove(thread);
    }
    if (work == Work::kInspect &&
        !entry::Run("connection panel", [&] { return Inspect(thread); })) {
      watch.SetAutomatic(false);
      RestoreInventoryCursor(thread);
      Remove(thread);
    }
    return ue::Step::kDone;
  });
  if (!queued) {
    // No callback will consume the pending inspection. Retire it here.
    static_cast<void>(panel.watch.Begin());
    panel.watch.SetAutomatic(false);
    RestoreInventoryCursor(game_thread);
    Remove(game_thread);
  }
}

// std-exception: hot-reload until #97 -- only a live game thread may restore the menu flag.
// A final unload during a stall or a busy owner can leave this development-only
// preference on the surviving inventory. No handler or pointer to mod code stays
// with it. Close the inventory before unloading (research/connection-ui.md).
void RemoveConnectionPanel() {
  // A timed-out command can be abandoned. A resumed tick or queued inspection
  // must still remove the old panel, even if shutdown is waiting on another job.
  State().watch.RequestStop();
  if (!ue::Ticked()) return;
  const auto ran = ue::RunOnGameThread(
      [](ue::GameThread thread) {
        State().watch.Stop();
        RestoreInventoryCursor(thread);
        Remove(thread);
      },
      std::chrono::seconds(2));
  if (!ran) gml::mod::CurrentHost().Error("connection panel: {}", ran.error().message);
}

#endif
}  // namespace cvap::cv
