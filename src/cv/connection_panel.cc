// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/connection_panel.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "gml/mod.h"

#include "base/entry.h"
#include "base/error.h"
#include "cv/flow.h"
#include "cv/instance.h"
#ifdef CVAP_DEV
#include "cv/button_events.h"
#include "cv/inventory_cursor.h"
#include "cv/pointer_receiver.h"
#endif
#include "cv/modules.h"
#include "cv/ui.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {
namespace {

// Looked up once per load: the idle cleanup check reads it every tick.
MountedPanel& Mounted() {
  static MountedPanel* const kSaved = [] {
    if (auto* saved = gml::mod::CurrentHost().State<MountedPanel>("cvap.connection-panel.v1")) {
      return saved;
    }
    static MountedPanel local;
    return &local;
  }();
  return *kSaved;
}

// The private root is exactly the native Border spawned under this widget tree.
bool IsPanelRoot(ue::Object border, ue::Object tree) {
  return border && tree && ue::ClassOf(border) == Ui().border.Type() && Ui().widget_tree.Is(tree) &&
         ue::Outer(border) == tree;
}

#ifdef CVAP_DEV
ue::Object LiveBorder(ue::GameThread thread) {
  const auto& panel = Mounted();
  if (!panel.border) return {};
  const auto border = ue::StillAt(thread, panel.index, panel.border);
  const auto tree = ue::StillAt(thread, panel.tree_index, panel.tree);
  return IsPanelRoot(border, tree) ? border : ue::Object{};
}
#endif

}  // namespace

// StillAt rejects both a busy object and a replaced one. Only the slot's
// occupant tells them apart; a busy object's memory is never read here.
RecordedSlot ProbeRecorded(ue::GameThread game_thread, int index, ue::Object object) {
  if (!object) return RecordedSlot::kGone;
  if (ue::StillAt(game_thread, index, object)) return RecordedSlot::kLive;
  if (index >= 0 && index < ue::detail::ObjectCount() && ue::detail::ObjectAt(index) == object) {
    return RecordedSlot::kBusy;
  }
  return RecordedSlot::kGone;
}

void RemovePriorConnectionPanel(ue::GameThread game_thread) {
  if (!Ui().group.Ready() || !Ui().border.Type()) return;
  const auto probe = [game_thread](int index, ue::Object object) {
    return ProbeRecorded(game_thread, index, object);
  };
  // Both are live here. A border that isn't ours any more is forgotten, not removed.
  const auto detach = [game_thread](ue::Object border, ue::Object tree) {
    if (IsPanelRoot(border, tree)) {
      Ui().widget.remove_from_parent.Call(game_thread, border);
    }
  };
  static_cast<void>(Mounted().Retire(probe, detach));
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

// Fixed canvas order after the four preview children. Only one button in each
// column is visible at a time. The status and offer follow, both inert.
struct ButtonSpec {
  SettingsAction target;
  const char16_t* label;
  bool right;
};
constexpr std::array kButtons{
    ButtonSpec{.target = SettingsAction::kConnect, .label = u"Connect", .right = false},
    ButtonSpec{.target = SettingsAction::kReconnect, .label = u"Reconnect", .right = false},
    ButtonSpec{.target = SettingsAction::kDisconnect, .label = u"Disconnect", .right = true},
    ButtonSpec{.target = SettingsAction::kYes, .label = u"Yes", .right = false},
    ButtonSpec{.target = SettingsAction::kNo, .label = u"No", .right = true}};
constexpr int32_t kFirstButton = 4;
constexpr int32_t kMessage = kFirstButton + static_cast<int32_t>(kButtons.size());
constexpr int32_t kOffer = kMessage + 1;
// Keep the full seed and slot together above the dialog on the 1920 x 1080 canvas.
constexpr AnchorData kOfferArea{.left = 260, .top = 110, .right = 1400, .bottom = 280};

struct PrivateWidget {
  ue::Object widget;
  int index = -1;
};

struct ActionWidgets {
  std::array<PrivateWidget, kButtons.size()> buttons{};
  PrivateWidget message;
  PrivateWidget offer;
  PointerOwner owner;
  ActionView view;
  uint64_t next_refresh = 0;
};

struct Panel {
  ConnectionPanelWatch watch;
  ReadPanelText read = nullptr;
  StatsOwner owner;
  std::optional<ue::FName> name;
  std::map<std::u16string, ue::FText> captions;
  std::optional<PanelCaption> shown;
  std::optional<SettingsWatch> settings;
  std::optional<ActionWidgets> actions;
  uint64_t generation = 0;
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

// Retain only the obligation to switch the menu's mouse events back on.
MenuMouseGate* GateState() {
  static auto* const kSaved =
      gml::mod::CurrentHost().State<MenuMouseGate>("cvap.menu-mouse-gate.v1");
  return kSaved;
}

// Both groups resolve before any class check or call. Unresolved declarations keep an
// obligation: a class check against them would mistake the menu for a replacement.
[[nodiscard]] Result<void> GateReady() {
  for (const auto* group : {&Ui().group, &Ui().panel_group, &Ui().mouse_group}) {
    if (const auto ready = group->Ready(); !ready) return ready;
  }
  return {};
}

// The recorded menu if it is still the same live field menu, else empty.
[[nodiscard]] ue::Object GateMenu(ue::GameThread thread, const InventoryOwner& owner) {
  const auto live = ue::StillAt(thread, owner.menu_index, owner.menu);
  if (!live || ue::NameOf(live) != owner.name || !Ui().menu.Is(live)) return {};
  return live;
}

[[nodiscard]] Result<bool> ReadMouse(ue::GameThread thread, const InventoryOwner& owner) {
  if (const auto ready = GateReady(); !ready) return std::unexpected(ready.error());
  const auto live = GateMenu(thread, owner);
  if (!live) return Fail("Settings mouse gate owner unavailable");
  return Ui().mouse_enabled.Call(thread, live);
}

// A busy menu is retried. A replaced or renamed one needs no restore and is never written.
[[nodiscard]] Result<void> WriteMouse(ue::GameThread thread, const InventoryOwner& owner,
                                      bool enabled) {
  if (const auto ready = GateReady(); !ready) return ready;
  if (owner.Busy(thread)) return Fail("Settings mouse gate owner temporarily unavailable");
  const auto live = GateMenu(thread, owner);
  if (!live) {
    if (enabled) return {};
    return Fail("Settings mouse gate owner changed");
  }
  Ui().set_mouse_enabled.Call(thread, live, enabled);
  // The setter runs game code. Read back only from the same menu.
  if (GateMenu(thread, owner) != live) return Fail("Settings mouse gate owner changed");
  if (Ui().mouse_enabled.Call(thread, live) != enabled) {
    return Fail("the menu's mouse flag was not written");
  }
  return {};
}

[[nodiscard]] Result<void> OpenGate(ue::GameThread thread) {
  auto* gate = GateState();
  if (gate == nullptr) return {};
  return RestoreMenuMouse(thread, *gate);
}

void RestoreMouseGate(ue::GameThread thread) {
  entry::Run("restore Settings mouse gate", [&] { return OpenGate(thread); });
}

[[nodiscard]] Result<void> EndActions(ue::GameThread thread) {
  auto& panel = State();
  if (!panel.actions || panel.actions->owner.generation == 0) return {};
  ForgetButtons(thread);
  const auto owner = std::exchange(panel.actions->owner, PointerOwner{});
  if (!panel.shown) return Fail("Settings owner expired");
  const auto hidden = panel.shown->actions(thread, {.owner = owner, .event = ActionEvent::kHide});
  if (!hidden) return std::unexpected(hidden.error());
  return {};
}

void Remove(ue::GameThread thread) {
  entry::Run("close Settings actions", [&] { return EndActions(thread); });
  State().actions.reset();
  RestoreMouseGate(thread);
  State().settings.reset();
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

Result<void> RestoreMenuMouse(ue::GameThread game_thread, MenuMouseGate& gate) {
  return gate.Open([game_thread](const InventoryOwner& owner, bool enabled) {
    return WriteMouse(game_thread, owner, enabled);
  });
}

Result<void> ActionView::Dispatch(
    const ButtonBatch& batch,
    const std::function<Result<void>(SettingsAction, ButtonEvent)>& send) const {
  if (batch.overflow || batch.count > batch.events.size()) return Fail("Settings input lost");
  for (std::size_t i = 0; i < batch.count; ++i) {
    const auto edge = batch.events.at(i);
    if (edge.control == 0 || edge.control > kButtons.size()) return Fail("unknown Settings button");
    const auto target = kButtons.at(edge.control - 1).target;
    // An idle refresh can hide Yes while it is held. Its trailing up belongs
    // to the previous offer and must not dismiss the waiting dialog.
    if (!Shows(target)) {
      if (edge.edge == ButtonEdge::kPressed) return Fail("Settings action expired");
      return {};
    }
    const auto sent = send(target, edge);
    // Release itself can refresh the view before Slate's Clicked callback.
    if (!sent || edge.edge == ButtonEdge::kClicked || !Shows(target)) return sent;
  }
  return {};
}

bool ActionView::Valid() const {
  if (!NeedsRefresh()) return offer.empty();
  if (connect || reconnect || disconnect || confirm_disconnect) return false;
  if (message.empty() || message.contains(u'\0')) return false;
  return confirm_bind != cancel_bind && confirm_bind == !offer.empty() && !offer.contains(u'\0');
}

bool ActionView::OfferFits(float width, float height) const {
  return confirm_bind && Valid() && width > 0 && width <= kOfferArea.right && height > 0 &&
         height <= kOfferArea.bottom;
}

bool ActionView::Shows(SettingsAction target) const {
  using enum SettingsAction;
  if (!Valid()) return false;
  if (cancel_bind) return target == kNo;
  if (confirm_disconnect || confirm_bind) return target == kYes || target == kNo;
  if (target == kDisconnect) return disconnect;
  if (connect == reconnect) return false;
  return target == (connect ? kConnect : kReconnect);
}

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

[[nodiscard]] Result<ue::Object> Spawn(ue::GameThread thread, ue::Object tree,
                                       const ue::Bind& type) {
  const auto widget =
      Ui().statics.spawn_object.Call(thread, ue::Class(type.Type().Address()), tree);
  if (!widget) return Fail(std::format("could not create panel {}", type.Name()));
  if (!ue::LiveObject(thread, widget.Address()) || ue::ClassOf(widget) != type.Type() ||
      ue::IsTemplate(widget) || ue::Outer(widget) != tree) {
    return Fail(std::format("invalid panel {} from SpawnObject", type.Name()));
  }
  return widget;
}

[[nodiscard]] Result<ue::Object> StyledText(ue::GameThread thread, ue::Object tree,
                                            ue::Object style, const ue::FText& text) {
  const auto& ui = Ui();
  const auto block = Spawn(thread, tree, ui.text_block);
  if (!block) return block;
  ui.text_block.set_font.Call(thread, *block, ui.text_block.font.Read(style));
  ui.text_block.set_color.Call(thread, *block, ui.text_block.color.Read(style));
  ui.text_block.set_text.Call(thread, *block, text);
  return block;
}

[[nodiscard]] Result<ue::Object> MakeCard(ue::GameThread thread, ue::Object tree, ue::Object style,
                                          const ue::FText& text, PanelTint tint) {
  const auto& ui = Ui();
  const auto border = Spawn(thread, tree, ui.border);
  if (!border) return border;
  const auto block = StyledText(thread, tree, style, text);
  if (!block) return block;

  ui.visibility.set_visibility.Call(thread, *border, SlateVisibility::kHidden);
  ui.border.set_brush_color.Call(thread, *border, Background(tint));
  ui.border.set_padding.Call(thread, *border, kPadding);
  if (!ui.content.add_child.Call(thread, *border, *block)) {
    return Fail("could not assemble the connection panel");
  }
  return *border;
}

[[nodiscard]] Result<bool> Current(ue::GameThread thread, StatsOwner owner,
                                   const PanelCaption& shown) {
  const auto now = Selection(thread);
  if (!now) return std::unexpected(now.error());
  return now->tree && *now == owner && LiveBorder(thread) && shown.held(thread);
}

// Record the border before adding it so even a failed fit check can remove it.
void Remember(ue::GameThread thread, ue::Object card, ue::Object tree) {
  thread.Check();
  Mounted() = {.border = card,
               .index = ue::ObjectIndex(card),
               .tree = tree,
               .tree_index = ue::ObjectIndex(tree)};
}

[[nodiscard]] Result<void> InsertHiddenCard(ue::GameThread thread, StatsOwner owner,
                                            ue::Object canvas, ue::Object card) {
  const auto& ui = Ui();
  if (State().watch.Stopping()) return Fail("preview stopping");
  Remember(thread, card, owner.tree);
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

// The Settings control splits the proven 680 x 84 footer, leaving a 16-unit gap.
// The private canvas and root use the parent design size (research/connection-ui.md,
// "Settings control"). The opt-in action buttons sit below the open dialog.
constexpr AnchorData kScreen{.right = 1920, .bottom = 1080};
constexpr AnchorData kStrip{.left = 1094, .top = 924, .right = 504, .bottom = 84};
constexpr AnchorData kControl{.left = 1614, .top = 924, .right = 160, .bottom = 84};
constexpr AnchorData kDialog{.left = 620, .top = 410, .right = 680, .bottom = 260};
constexpr AnchorData kStatus{.left = 620, .top = 682, .right = 680, .bottom = 68};
constexpr AnchorData kPrimary{.left = 620, .top = 762, .right = 332, .bottom = 84};
constexpr AnchorData kSecondary{.left = 968, .top = 762, .right = 332, .bottom = 84};

constexpr AnchorData OfferPlacement(float width, float height) {
  const float span = std::max(kDialog.right, width);
  return {.left = (kScreen.right - span) / 2,
          .top = kDialog.top - 20 - height,
          .right = span,
          .bottom = height};
}

// Representative sizes exercise a short offer and one wider than the dialog.
static_assert(OfferPlacement(300, 96).left == kDialog.left);
static_assert(OfferPlacement(300, 96).top == kDialog.top - 20 - 96);
static_assert(OfferPlacement(1400, 280).left == 260);
static_assert(OfferPlacement(1400, 280).top == 110);

[[nodiscard]] Result<int32_t> FrontOrder(ue::GameThread thread, ue::Object canvas) {
  const auto& ui = Ui();
  const auto count = ui.panel.get_children_count.Call(thread, canvas);
  if (count <= 0 || std::cmp_greater(count, kSearchLimit)) {
    return Fail("unexpected Stats child count");
  }

  int32_t order = 0;
  for (int32_t i = 0; i < count; ++i) {
    const auto child = ui.panel.get_child_at.Call(thread, canvas, i);
    if (!ui.widget.Is(child)) return Fail("Stats child missing");
    const auto slot = ui.widget_slot.Read(child);
    if (!ui.canvas_slot.Is(slot)) return Fail("Stats slot missing");
    order = std::max(order, ui.settings_slot.order.Call(thread, slot));
  }
  if (order == std::numeric_limits<int32_t>::max()) return Fail("no layer above Stats");
  return order + 1;
}

[[nodiscard]] Result<void> Place(ue::GameThread thread, ue::Object canvas, ue::Object child,
                                 AnchorData placement, int32_t order) {
  const auto& ui = Ui();
  const auto slot = ui.canvas.add_child_to_canvas.Call(thread, canvas, child);
  if (!ui.canvas_slot.Is(slot)) return Fail("Settings canvas slot missing");
  ui.canvas_slot.set_layout.Call(thread, slot, placement);
  ui.settings_slot.set_order.Call(thread, slot, order);
  if (ui.settings_slot.order.Call(thread, slot) != order) return Fail("Settings layer mismatch");
  return {};
}

// Set only the resolved IsFocusable field on a fresh private widget, before its Slate
// counterpart exists. Never change a default object or a stock menu control.
template <typename Type>
[[nodiscard]] Result<ue::Object> MouseOnly(ue::GameThread thread, ue::Object tree,
                                           const Type& type) {
  const auto widget = Spawn(thread, tree, type);
  if (!widget) return widget;
  const auto set =
      SetBoolPropertyByName(thread, *widget, ue::NameOf(type.focusable.Found()), false);
  if (!set) return std::unexpected(set.error());
  if (type.focusable.Read(*widget)) return Fail("Settings control still focusable");
  return widget;
}

struct SettingsWidgets {
  ue::Object strip;
  ue::Object dimmer;
  ue::Object dialog;
  ue::Object toggle;
  ue::Object layer;
};

[[nodiscard]] Result<SettingsWidgets> MakeSettings(ue::GameThread thread, ue::Object tree,
                                                   ue::Object style, ue::Object strip,
                                                   const PanelCaption& shown) {
  const auto& ui = Ui();
  const auto label = Caption(thread, u"Settings");
  if (!label) return std::unexpected(label.error());
  const auto* hint = State().watch.Actions() && shown.actions
                         ? u"\n\nClick Settings to return"
                         : u"\n\nActions disabled    ·    Click Settings to return";
  const auto body = Caption(thread, u"Archipelago Settings\n\n" + shown.text + hint);
  if (!body) return std::unexpected(body.error());
  const auto dialog = MakeCard(thread, tree, style, *body, PanelTint::kNeutral);
  if (!dialog) return std::unexpected(dialog.error());

  const auto dimmer = MouseOnly(thread, tree, ui.button);
  if (!dimmer) return std::unexpected(dimmer.error());
  ui.button.set_background.Call(thread, *dimmer, {.red = 0, .green = 0, .blue = 0, .alpha = 0.76F});
  const auto toggle = MouseOnly(thread, tree, ui.checkbox);
  if (!toggle) return std::unexpected(toggle.error());
  const auto block = StyledText(thread, tree, style, *label);
  if (!block) return std::unexpected(block.error());
  if (!ui.content.add_child.Call(thread, *toggle, *block)) {
    return Fail("Settings label missing");
  }
  ui.visibility.set_visibility.Call(thread, *block, SlateVisibility::kHitTestInvisible);
  ui.visibility.set_visibility.Call(thread, *toggle, SlateVisibility::kVisible);
  ui.visibility.set_visibility.Call(thread, strip, SlateVisibility::kHitTestInvisible);
  ui.visibility.set_visibility.Call(thread, *dimmer, SlateVisibility::kHidden);
  return SettingsWidgets{
      .strip = strip, .dimmer = *dimmer, .dialog = *dialog, .toggle = *toggle, .layer = {}};
}

[[nodiscard]] Result<void> AssembleSettings(ue::GameThread thread, ue::Object layer,
                                            const SettingsWidgets& widgets) {
  const auto strip = Place(thread, layer, widgets.strip, kStrip, 0);
  if (!strip) return strip;
  const auto dimmer = Place(thread, layer, widgets.dimmer, kScreen, 1);
  if (!dimmer) return dimmer;
  const auto dialog = Place(thread, layer, widgets.dialog, kDialog, 2);
  if (!dialog) return dialog;
  return Place(thread, layer, widgets.toggle, kControl, 3);
}

bool DownAndUp(ue::Object button) {
  const auto& ui = Ui();
  return !ui.button.focusable.Read(button) &&
         ui.action_button.click_method.Read(button) == ButtonClickMethod::kDownAndUp &&
         ui.action_button.touch_method.Read(button) == ButtonTouchMethod::kDownAndUp;
}

[[nodiscard]] Result<ue::Object> MakeButton(ue::GameThread thread, ue::Object tree,
                                            ue::Object style, const ButtonSpec& spec) {
  const auto& ui = Ui();
  const auto button = MouseOnly(thread, tree, ui.button);
  if (!button) return button;
  // Steam UButton::RebuildWidget copies all three properties into Slate when
  // mounted (research/connection-ui.md). Require the readbacks before parenting.
  ui.action_button.set_click.Call(thread, *button, ButtonClickMethod::kDownAndUp);
  ui.action_button.set_touch.Call(thread, *button, ButtonTouchMethod::kDownAndUp);
  if (!DownAndUp(*button)) return Fail("Settings button configuration failed");
  ui.button.set_background.Call(thread, *button, Background(PanelTint::kNeutral));
  ui.visibility.set_visibility.Call(thread, *button, SlateVisibility::kHidden);
  const auto label = Caption(thread, spec.label);
  if (!label) return std::unexpected(label.error());
  const auto block = StyledText(thread, tree, style, *label);
  if (!block) return block;
  ui.visibility.set_visibility.Call(thread, *block, SlateVisibility::kHitTestInvisible);
  if (!ui.content.add_child.Call(thread, *button, *block)) {
    return Fail("Settings action label missing");
  }
  return button;
}

[[nodiscard]] Result<void> InsertActions(ue::GameThread thread, ue::Object layer, ue::Object tree,
                                         ue::Object style) {
  if (const auto ready = Ui().actions_group.Ready(); !ready) return ready;
  ActionWidgets widgets;
  for (std::size_t i = 0; i < kButtons.size(); ++i) {
    const auto& spec = kButtons.at(i);
    const auto button = MakeButton(thread, tree, style, spec);
    if (!button) return std::unexpected(button.error());
    const auto placed = Place(thread, layer, *button, spec.right ? kSecondary : kPrimary, 3);
    if (!placed) return placed;
    widgets.buttons.at(i) = {.widget = *button, .index = ue::ObjectIndex(*button)};
  }
  const auto text = Caption(thread, u" ");
  if (!text) return std::unexpected(text.error());
  const auto add_text = [&](PrivateWidget& saved, AnchorData bounds) -> Result<void> {
    const auto label = StyledText(thread, tree, style, *text);
    if (!label) return std::unexpected(label.error());
    Ui().visibility.set_visibility.Call(thread, *label, SlateVisibility::kHidden);
    saved = {.widget = *label, .index = ue::ObjectIndex(*label)};
    return Place(thread, layer, *label, bounds, 3);
  };
  if (const auto status = add_text(widgets.message, kStatus); !status) return status;
  if (const auto offer = add_text(widgets.offer, kOfferArea); !offer) return offer;
  State().actions = std::move(widgets);
  return {};
}

// One recorded root holds every Settings widget, so the existing removal takes them all.
[[nodiscard]] Result<void> InsertSettings(ue::GameThread thread, StatsOwner owner,
                                          ue::Object canvas, ue::Object style, ue::Object strip,
                                          const PanelCaption& shown) {
  const auto& ui = Ui();
  const auto order = FrontOrder(thread, canvas);
  if (!order) return std::unexpected(order.error());
  const auto root = Spawn(thread, owner.tree, ui.border);
  if (!root) return std::unexpected(root.error());
  const auto layer = Spawn(thread, owner.tree, ui.canvas);
  if (!layer) return std::unexpected(layer.error());
  ui.visibility.set_visibility.Call(thread, *root, SlateVisibility::kHidden);
  ui.visibility.set_visibility.Call(thread, *layer, SlateVisibility::kSelfHitTestInvisible);
  ui.border.set_padding.Call(thread, *root, {});
  ui.border.set_brush_color.Call(thread, *root, {});
  if (!ui.content.add_child.Call(thread, *root, *layer)) return Fail("Settings layer missing");

  const auto widgets = MakeSettings(thread, owner.tree, style, strip, shown);
  if (!widgets) return std::unexpected(widgets.error());
  const auto built = AssembleSettings(thread, *layer, *widgets);
  if (!built) return built;
  if (State().watch.Actions() && shown.actions) {
    const auto actions = InsertActions(thread, *layer, owner.tree, style);
    if (!actions) return actions;
  }

  if (State().watch.Stopping()) return Fail("preview stopping");
  Remember(thread, *root, owner.tree);
  const auto placed = Place(thread, canvas, *root, kScreen, *order);
  if (!placed) return placed;
  ui.visibility.force_layout_prepass.Call(thread, *root);
  const auto card = ui.visibility.get_desired_size.Call(thread, strip);
  const auto control = ui.visibility.get_desired_size.Call(thread, widgets->toggle);
  const auto body = ui.visibility.get_desired_size.Call(thread, widgets->dialog);
  if (!SettingsFit(card.x, card.y, control.x, control.y, body.x, body.y)) {
    return Fail("Settings control does not fit");
  }
  return {};
}

// Reacquire the four common siblings through our recorded root. None of these
// widgets points back to DLL code, including on a timed-out unload.
[[nodiscard]] Result<SettingsWidgets> ReadSettings(ue::GameThread thread) {
  const auto root = LiveBorder(thread);
  const auto& ui = Ui();
  if (!root || !ui.border.Is(root)) return Fail("Settings root expired");
  const auto child = [&](ue::Object parent, int32_t index, const ue::Bind& type) {
    const auto widget = ui.panel.get_child_at.Call(thread, parent, index);
    if (!ue::LiveObject(thread, widget.Address()) || ue::ClassOf(widget) != type.Type() ||
        ue::Outer(widget) != State().owner.tree || ue::IsTemplate(widget)) {
      return ue::Object{};
    }
    return widget;
  };
  const auto layer = child(root, 0, ui.canvas);
  const auto expected = State().actions ? kOffer + 1 : kFirstButton;
  if (!layer || ui.panel.get_children_count.Call(thread, layer) != expected) {
    return Fail("Settings layout expired");
  }
  SettingsWidgets widgets{.strip = child(layer, 0, ui.border),
                          .dimmer = child(layer, 1, ui.button),
                          .dialog = child(layer, 2, ui.border),
                          .toggle = child(layer, 3, ui.checkbox),
                          .layer = layer};
  if (!widgets.strip || !widgets.dimmer || !widgets.dialog || !widgets.toggle) {
    return Fail("Settings control expired");
  }
  return widgets;
}

SettingsSample Sample(ue::GameThread thread, const SettingsWidgets& widgets) {
  const auto& ui = Ui();
  const auto toggle = widgets.toggle;
  return {.pressed = ui.checkbox.pressed.Call(thread, toggle),
          .captured = ui.settings_widget.captured.Call(thread, toggle),
          .hovered = ui.hovered.Call(thread, toggle),
          .checked = ui.checkbox.checked.Call(thread, toggle),
          .focused = ui.settings_widget.focused.Call(thread, toggle) ||
                     ui.settings_widget.focused.Call(thread, widgets.dimmer),
          .dimmer_hovered = ui.hovered.Call(thread, widgets.dimmer)};
}

// The control's own group and the shared Slot, IsHovered and by-name setter.
[[nodiscard]] Result<void> SettingsReady() {
  for (const auto* group : {&Ui().settings_group, &Ui().slot_group, &Ui().mouse_group,
                            &InventoryCursorDeclarations()}) {
    if (const auto ready = group->Ready(); !ready) return ready;
  }
  return {};
}

// The view's own menu: the live field menu whose widget tree holds the panel.
[[nodiscard]] Result<void> CloseGate(ue::GameThread thread) {
  auto* gate = GateState();
  if (gate == nullptr) return Fail("Settings mouse gate reload storage unavailable");
  const auto menu = FieldMenu(thread, MenuRead::kPreview);
  if (!menu) return std::unexpected(menu.error());
  if (!*menu || ue::Outer(State().owner.tree) != *menu) return Fail("Settings menu changed");
  const InventoryOwner owner{
      .menu = *menu, .name = ue::NameOf(*menu), .menu_index = ue::ObjectIndex(*menu)};
  return gate->Close(
      owner, [thread](const InventoryOwner& held) { return ReadMouse(thread, held); },
      [thread](const InventoryOwner& held, bool enabled) {
        return WriteMouse(thread, held, enabled);
      });
}

// Reacquire through the mounted root and check the slots recorded before
// publication. A queued notification for a replaced child must do nothing.
bool ActionChild(ue::GameThread thread, ue::Object layer, int32_t position, PrivateWidget saved,
                 const ue::Bind& type) {
  const auto child = Ui().panel.get_child_at.Call(thread, layer, position);
  return child && child == ue::StillAt(thread, saved.index, saved.widget) &&
         ue::ClassOf(child) == type.Type() && ue::Outer(child) == State().owner.tree &&
         !ue::IsTemplate(child);
}

[[nodiscard]] Result<void> CheckActions(ue::GameThread thread, ue::Object layer,
                                        const ActionWidgets& widgets) {
  const auto& ui = Ui();
  if (const auto ready = ui.actions_group.Ready(); !ready) return ready;
  if (!ActionChild(thread, layer, kMessage, widgets.message, ui.text_block) ||
      !ActionChild(thread, layer, kOffer, widgets.offer, ui.text_block)) {
    return Fail("Settings result expired");
  }
  for (std::size_t i = 0; i < kButtons.size(); ++i) {
    const auto button = widgets.buttons.at(i);
    const auto position = kFirstButton + static_cast<int32_t>(i);
    if (!ActionChild(thread, layer, position, button, ui.button) || !DownAndUp(button.widget) ||
        !ui.action_widget.enabled.Call(thread, button.widget) ||
        ui.settings_widget.focused.Call(thread, button.widget)) {
      return Fail("Settings button expired");
    }
  }
  return {};
}

[[nodiscard]] Result<void> ShowControl(ue::GameThread thread, ue::Object widget,
                                       SlateVisibility visibility, AnchorData bounds) {
  const auto& ui = Ui();
  ui.visibility.set_visibility.Call(thread, widget, visibility);
  if (ui.action_widget.visible.Call(thread, widget) != visibility) {
    return Fail("Settings visibility mismatch");
  }
  if (visibility == SlateVisibility::kHidden) return {};
  ui.visibility.force_layout_prepass.Call(thread, widget);
  const auto size = ui.visibility.get_desired_size.Call(thread, widget);
  if (size.x > 0 && size.x <= bounds.right && size.y > 0 && size.y <= bounds.bottom) return {};
  return Fail("Settings action does not fit");
}

[[nodiscard]] Result<void> ShowLabel(ue::GameThread thread, ue::Object label,
                                     const std::u16string& caption, AnchorData bounds) {
  using enum SlateVisibility;
  if (caption.empty()) return ShowControl(thread, label, kHidden, bounds);
  const auto text = Caption(thread, caption);
  if (!text) return std::unexpected(text.error());
  Ui().text_block.set_text.Call(thread, label, *text);
  return ShowControl(thread, label, kHitTestInvisible, bounds);
}

std::optional<Vector2D> VisibleOfferSize(ue::GameThread thread, ue::Object label,
                                         const ActionView& view) {
  const auto& ui = Ui();
  if (ui.action_widget.visible.Call(thread, label) != SlateVisibility::kHitTestInvisible) {
    return std::nullopt;
  }
  const auto size = ui.visibility.get_desired_size.Call(thread, label);
  if (!view.OfferFits(size.x, size.y)) return std::nullopt;
  return size;
}

[[nodiscard]] Result<void> PlaceOffer(ue::GameThread thread, ue::Object widget,
                                      const ActionView& view) {
  const auto size = VisibleOfferSize(thread, widget, view);
  if (!size) return Fail("Settings offer does not fit");
  const auto& ui = Ui();
  const auto slot = ui.widget_slot.Read(widget);
  if (!ui.canvas_slot.Is(slot)) return Fail("Settings offer slot missing");
  ui.canvas_slot.set_layout.Call(thread, slot, OfferPlacement(size->x, size->y));
  return {};
}

[[nodiscard]] Result<void> DisplayActions(ue::GameThread thread, ActionWidgets& widgets,
                                          ActionView view) {
  using enum SlateVisibility;
  if (!view.Valid()) return Fail("invalid Settings choices");

  const auto message = ShowLabel(thread, widgets.message.widget, view.message, kStatus);
  if (!message) return message;
  const auto offer = ShowLabel(thread, widgets.offer.widget, view.offer, kOfferArea);
  if (!offer) return offer;

  if (view.confirm_bind) {
    const auto placed = PlaceOffer(thread, widgets.offer.widget, view);
    if (!placed) return placed;
  }

  for (std::size_t i = 0; i < kButtons.size(); ++i) {
    const auto visible = view.Shows(kButtons.at(i).target) ? kVisible : kHidden;
    const auto set = ShowControl(thread, widgets.buttons.at(i).widget, visible, kPrimary);
    if (!set) return set;
  }
  widgets.view = std::move(view);
  return {};
}

[[nodiscard]] Result<void> ToggleActions(ue::GameThread thread, ue::Object layer, bool show) {
  auto& panel = State();
  if (!panel.actions) return {};
  auto& widgets = *panel.actions;
  if (const auto checked = CheckActions(thread, layer, widgets); !checked) return checked;
  if (!show) {
    if (const auto ended = EndActions(thread); !ended) return ended;
    return DisplayActions(thread, widgets, {});
  }
  if (panel.generation == std::numeric_limits<uint64_t>::max()) return Fail("Settings exhausted");
  const auto id = ++panel.generation;
  if (!panel.shown) return Fail("Settings owner expired");
  const PointerOwner owner{.generation = id, .selection = id, .focus = id};
  auto view = panel.shown->actions(thread, {.owner = owner, .event = ActionEvent::kShow});
  if (!view) return std::unexpected(view.error());
  widgets.owner = owner;
  const auto shown = DisplayActions(thread, widgets, std::move(*view));
  if (!shown) return shown;
  std::array<ButtonWatch, kButtons.size()> controls{};
  for (std::size_t i = 0; i < controls.size(); ++i) {
    controls.at(i) = {.address = widgets.buttons.at(i).widget.Address(), .control = i + 1};
  }
  return WatchButtons(thread, id, controls);
}

ActionEvent ToActionEvent(ButtonEdge edge) {
  if (edge == ButtonEdge::kPressed) return ActionEvent::kPressed;
  if (edge == ButtonEdge::kReleased) return ActionEvent::kReleased;
  return ActionEvent::kClicked;
}

[[nodiscard]] Result<void> SendAction(ue::GameThread thread, ActionWidgets& widgets,
                                      SettingsAction target, ButtonEvent edge, uint64_t batch) {
  const auto index = edge.control - 1;
  const auto button = widgets.buttons.at(index).widget;
  auto& panel = State();
  if (Ui().action_widget.visible.Call(thread, button) != SlateVisibility::kVisible ||
      !panel.shown || panel.watch.Stopping()) {
    return Fail("Settings action expired");
  }
  if (target == SettingsAction::kYes && widgets.view.confirm_bind &&
      !VisibleOfferSize(thread, widgets.offer.widget, widgets.view)) {
    return Fail("Settings offer no longer visible");
  }
  const ActionInput input{.owner = widgets.owner,
                          .event = ToActionEvent(edge.edge),
                          .target = target,
                          .control = edge.control,
                          .batch = batch};
  auto view = panel.shown->actions(thread, input);
  if (!view) return std::unexpected(view.error());
  if (*view == widgets.view) return {};
  return DisplayActions(thread, widgets, std::move(*view));
}

[[nodiscard]] Result<void> PumpActions(ue::GameThread thread, ue::Object layer) {
  auto& panel = State();
  if (!panel.actions || panel.actions->owner.generation == 0) return {};
  const auto batch = DrainButtons(thread);
  auto& widgets = *panel.actions;
  if (batch.overflow || batch.owner != widgets.owner.generation) return Fail("Settings input lost");
  if (batch.count == 0 &&
      (!widgets.view.NeedsRefresh() || ue::TickCount() < widgets.next_refresh)) {
    return {};
  }
  if (const auto checked = CheckActions(thread, layer, widgets); !checked) return checked;
  const auto menu = FieldMenu(thread, MenuRead::kPreview);
  if (!menu || !*menu || ue::Outer(panel.owner.tree) != *menu ||
      Ui().mouse_enabled.Call(thread, *menu)) {
    return Fail("Settings menu no longer isolated");
  }
  // Recheck the proposal at the hidden panel's six-tick cadence while idle.
  // A queued gesture gets priority and checks its original offer at delivery.
  widgets.next_refresh = ue::TickCount() + 6;
  if (batch.count == 0) {
    if (!panel.shown || panel.watch.Stopping()) return Fail("Settings owner expired");
    auto view =
        panel.shown->actions(thread, {.owner = widgets.owner, .event = ActionEvent::kRefresh});
    if (!view) return std::unexpected(view.error());
    if (*view == widgets.view) return {};
    return DisplayActions(thread, widgets, std::move(*view));
  }
  return widgets.view.Dispatch(batch, [&](SettingsAction target, ButtonEvent edge) {
    return SendAction(thread, widgets, target, edge, batch.id);
  });
}

[[nodiscard]] Result<void> InspectSettings(ue::GameThread thread) {
  if (const auto ready = SettingsReady(); !ready) return ready;
  const auto widgets = ReadSettings(thread);
  if (!widgets) return std::unexpected(widgets.error());
  auto& panel = State();
  if (!panel.settings || !panel.shown) return Fail("Settings owner missing");
  const auto change = panel.settings->Observe(Sample(thread, *widgets));

  using Change = SettingsWatch::Change;
  if (change == Change::kNone) return PumpActions(thread, widgets->layer);
  if (change == Change::kToggleHover || change == Change::kDimmerHover) {
    gml::mod::CurrentHost().Info("Settings {} hovered",
                                 change == Change::kToggleHover ? "control" : "dimmer");
    return PumpActions(thread, widgets->layer);
  }
  if (change == Change::kRetire) return Fail("ambiguous Settings gesture or focus change");
  // A transition rechecks the full identity, not only the character lifecycle.
  if (!panel.shown->current(thread) || panel.watch.Stopping()) return Fail("Settings expired");

  const bool show = change == Change::kShow;
  // Stock mouse dispatch is off exactly while the dimmed view is open.
  if (show) {
    if (const auto gated = CloseGate(thread); !gated) return gated;
  }
  if (const auto actions = ToggleActions(thread, widgets->layer, show); !actions) return actions;
  if (!show) {
    if (const auto restored = OpenGate(thread); !restored) return restored;
  }
  using enum SlateVisibility;
  const auto& ui = Ui();
  ui.visibility.set_visibility.Call(thread, widgets->dimmer, show ? kVisible : kHidden);
  ui.visibility.set_visibility.Call(thread, widgets->dialog, show ? kHitTestInvisible : kHidden);
  gml::mod::CurrentHost().Info("{}Settings view {}", panel.actions ? "" : "read-only ",
                               show ? "shown" : "hidden");
  return {};
}

// Retry an earlier root's removal first. Its record must never be overwritten
// while that root may still be mounted, an open dimmer included.
[[nodiscard]] bool PriorPanelRemoved(ue::GameThread thread) {
  RemovePriorConnectionPanel(thread);
  return !Mounted().Pending();
}

[[nodiscard]] Result<void> Mount(ue::GameThread thread, StatsOwner owner, ReadPanelText read,
                                 bool settings) {
  if (!PriorPanelRemoved(thread)) return Fail("earlier connection panel removal pending");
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

  const auto inserted = settings ? InsertSettings(thread, owner, canvas, style, *card, shown)
                                 : InsertHiddenCard(thread, owner, canvas, *card);
  if (!inserted) return inserted;

  const auto current = Current(thread, owner, shown);
  if (!current) return std::unexpected(current.error());
  if (!*current || !shown.current(thread) || State().watch.Stopping()) {
    return Fail("Stats preview expired");
  }

  State().owner = owner;
  State().shown = std::move(shown);
  if (settings) State().settings.emplace();
  ui.visibility.set_visibility.Call(
      thread, Mounted().border,
      settings ? SlateVisibility::kSelfHitTestInvisible : SlateVisibility::kHitTestInvisible);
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

SettingsWatch::Change SettingsWatch::Observe(SettingsSample sample) {
  if (sample.focused || sample.pressed != sample.captured) return Change::kRetire;
  if (sample.dimmer_hovered && (!visible_ || sample.hovered)) return Change::kRetire;
  // Any sample over the dimmer withdraws the control hover, reported or not.
  if (sample.dimmer_hovered) toggle_seen_ = false;
  // SCheckBox toggles on release. Decide only once nothing is held.
  if (sample.pressed) return Change::kNone;

  if (sample.checked == visible_) {
    if (sample.hovered && !std::exchange(toggle_seen_, true)) {
      dimmer_seen_ = false;
      return Change::kToggleHover;
    }
    if (sample.dimmer_hovered && !std::exchange(dimmer_seen_, true)) return Change::kDimmerHover;
    return Change::kNone;
  }
  // Require an instrumented control hover since the last transition or dimmer crossing.
  if (!toggle_seen_) return Change::kRetire;
  visible_ = sample.checked;
  toggle_seen_ = false;
  dimmer_seen_ = false;
  return visible_ ? Change::kShow : Change::kHide;
}

bool SettingsFit(float card_width, float card_height, float control_width, float control_height,
                 float dialog_width, float dialog_height) {
  return card_width > kPadding.left + kPadding.right && card_width <= kStrip.right &&
         card_height > kPadding.top + kPadding.bottom && card_height <= kStrip.bottom &&
         control_width > 0 && control_width <= kControl.right && control_height > 0 &&
         control_height <= kControl.bottom && dialog_width > kPadding.left + kPadding.right &&
         dialog_width <= kDialog.right && dialog_height > kPadding.top + kPadding.bottom &&
         dialog_height <= kDialog.bottom;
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

Result<void> SetSettingsControl(ue::GameThread game_thread, bool enabled) {
  auto& panel = State();
  if (!enabled) {
    panel.watch.SetSettings(false);
    if (panel.settings) Remove(game_thread);
    if (!panel.shown) return Mounted().CheckRemoved();
    return {};
  }
  if (const auto ready = SettingsReady(); !ready) return ready;
  if (!panel.watch.Automatic()) return Fail("enable automatic Stats first");
  if (panel.shown) return Fail("close the inventory before enabling the Settings control");
  panel.watch.SetSettings(true);
  return {};
}

Result<void> SetSettingsActions(ue::GameThread game_thread, bool enabled) {
  if (!enabled) return SetSettingsControl(game_thread, false);
  if (!ButtonEventsReady()) return Fail("Settings button observers unavailable");
  if (const auto ready = Ui().actions_group.Ready(); !ready) return ready;
  if (const auto set = SetSettingsControl(game_thread, true); !set) return set;
  State().watch.SetSettings(true, true);
  return {};
}

namespace {

PixelRect Bounds(ue::GameThread thread, ue::Object widget) {
  const auto& ui = Ui();
  const auto geometry = ui.settings_widget.geometry.Call(thread, widget);
  const auto size = ui.slate.local_size.Call(thread, geometry);
  const auto corner = [&](Vector2D local) {
    return std::get<0>(
        ui.slate.to_viewport.CallReading<3>(thread, widget, geometry, local, {}, {}));
  };
  const auto top_left = corner({.x = 0, .y = 0});
  const auto bottom_right = corner(size);
  return {.left = top_left.x, .top = top_left.y, .right = bottom_right.x, .bottom = bottom_right.y};
}

}  // namespace

Result<std::optional<SettingsPointer>> ReadSettingsPointer(ue::GameThread game_thread) {
  if (const auto ready = SettingsReady(); !ready) return std::unexpected(ready.error());
  const auto& panel = State();
  if (!panel.shown) {
    if (const auto removed = Mounted().CheckRemoved(); !removed) {
      return std::unexpected(removed.error());
    }
    return std::nullopt;
  }
  if (!panel.settings) return std::nullopt;
  const auto widgets = ReadSettings(game_thread);
  if (!widgets) return std::unexpected(widgets.error());
  return SettingsPointer{.sample = Sample(game_thread, *widgets),
                         .view = panel.settings->Visible(),
                         .control = Bounds(game_thread, widgets->toggle),
                         .dialog = Bounds(game_thread, widgets->dialog)};
}

Result<void> PreviewConnectionPanel(ue::GameThread game_thread) {
  auto& panel = State();
  if (const auto ready = PreviewAvailable(); !ready) return ready;
  if (panel.shown || panel.watch.Automatic()) return Fail("Stats preview already in use");
  const auto owner = Selection(game_thread);
  if (!owner) return std::unexpected(owner.error());
  if (!owner->tree) return Fail("open stable Offline Stats at 3840x2160 with 2x UI scale");
  const auto mounted = Mount(game_thread, *owner, panel.read, false);
  if (!mounted) Remove(game_thread);
  return mounted;
}

void ConnectionPanelWatch::SetAutomatic(bool enabled) {
  if (automatic_ == enabled) return;
  automatic_ = enabled;
  settings_ = false;
  actions_ = false;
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
    if (!*current) {
      Remove(thread);
      return {};
    }
    if (panel.settings) return InspectSettings(thread);
    return {};
  }
  if (!panel.watch.Automatic()) return {};
  // Wait, without retiring automatic Stats, until a busy earlier root is removed.
  if (!PriorPanelRemoved(thread)) return {};
  const auto owner = Selection(thread);
  if (!owner) return std::unexpected(owner.error());
  if (!panel.watch.ShouldMount(*owner, ue::TickCount())) return {};
  return Mount(thread, *owner, panel.read, panel.watch.Settings());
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

#endif

static bool CanRemovePrior() {
#ifdef CVAP_DEV
  return !State().shown && !State().watch.Stopping();
#else
  return true;
#endif
}

// At most one job, spaced six ticks, until the recorded root's slots are usable or replaced.
[[nodiscard]] static Result<void> QueuePriorRemoval(uint64_t tick) {
  static bool pending = false;
  static uint64_t next = 0;
  if (pending || tick < next) return {};
  next = tick + 6;
  const auto queued = ue::QueueOnGameThread("connection panel removal", [](ue::GameThread thread) {
    pending = false;
    if (CanRemovePrior()) RemovePriorConnectionPanel(thread);
    return ue::Step::kDone;
  });
  pending = queued.has_value();
  return queued;
}

#ifdef CVAP_DEV
// A restore that failed on a busy menu, or one left by an earlier load, retried every six
// ticks while no view is open.
[[nodiscard]] static Result<void> QueueGateRestore(uint64_t tick) {
  static bool pending = false;
  static uint64_t next = 0;
  if (pending || tick < next) return {};
  next = tick + 6;
  const auto queued = ue::QueueOnGameThread("Settings mouse gate", [](ue::GameThread thread) {
    pending = false;
    if (!(State().settings && State().settings->Visible())) RestoreMouseGate(thread);
    return ue::Step::kDone;
  });
  pending = queued.has_value();
  return queued;
}
#endif

void OnConnectionPanelTick([[maybe_unused]] ue::GameThread game_thread) {
  if (Mounted().Pending() && CanRemovePrior()) {
    entry::Run("queue connection panel removal",
               [&] { return QueuePriorRemoval(ue::TickCount()); });
  }
#ifdef CVAP_DEV
  auto& panel = State();
  if (auto* cursor = CursorState();
      cursor != nullptr && cursor->Changed() && !panel.watch.Automatic()) {
    entry::Run("queue inventory cursor cleanup",
               [&] { return panel.watch.RetryCleanup(*cursor, ue::TickCount()); });
  }
  if (auto* gate = GateState();
      gate != nullptr && gate->Closed() && !(panel.settings && panel.settings->Visible())) {
    entry::Run("queue Settings mouse gate restore",
               [&] { return QueueGateRestore(ue::TickCount()); });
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
#endif
}

#ifdef CVAP_DEV
// std-exception: hot-reload until #97 -- only a live game thread may restore the menu flags.
// A final unload during a stall or a busy owner can leave these development-only
// preferences (the cursor exemption and, with the view open, stock mouse events off), and
// the Settings widgets, on the surviving inventory. No handler or
// pointer to mod code stays with them; an open dimmer keeps taking left clicks until
// the menu goes. A later load removes the recorded root. Close the Settings view and
// the inventory before unloading (research/connection-ui.md, "Settings control").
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
