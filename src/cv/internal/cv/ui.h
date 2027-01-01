// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Shared native UMG declarations for the title and field menus. Use on the game thread
// after the relevant group resolved. A missing panel declaration leaves the title intact.
#ifndef SRC_CV_INTERNAL_CV_UI_H_
#define SRC_CV_INTERNAL_CV_UI_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "base/error.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

#ifdef CVAP_DEV
// Steam 1.53.93354 SlateCore SDK, the Button methods used by Settings.
enum class ButtonClickMethod : uint8_t { kDownAndUp = 0 };
enum class ButtonTouchMethod : uint8_t { kDownAndUp = 0 };

// ESlateVisibility in Steam 1.53.93354's UMG declarations (research/connection-ui.md).
enum class SlateVisibility : uint8_t {
  kVisible = 0,
  kHidden = 2,
  kHitTestInvisible = 3,
  kSelfHitTestInvisible = 4
};
// UMG and Slate classes and parameters from the Steam 1.53.93354 SDK.
// LinearColor is CoreUObject's four consecutive float channels, Margin is SlateCore's
// left, top, right, bottom (research/connection-ui.md, "Field menu panel").
struct LinearColor {
  static constexpr std::string_view kName = "LinearColor";
  float red, green, blue, alpha;
};
struct Margin {
  static constexpr std::string_view kName = "Margin";
  float left, top, right, bottom;
};
struct Vector2D {
  static constexpr std::string_view kName = "Vector2D";
  float x, y;
};
// SlateCore's FGeometry, opaque: 0x38 bytes, 4-aligned in the Steam 1.53.93354 SDK. Only
// passed back to SlateBlueprintLibrary; Resolve checks the size.
struct Geometry {
  static constexpr std::string_view kName = "Geometry";
  std::array<uint32_t, 0x38 / 4> words;
};

}  // namespace cvap::cv

template <>
struct cvap::ue::GameEnum<cvap::cv::ButtonClickMethod> {
  static constexpr auto kName = "EButtonClickMethod";
  static constexpr std::array kValues{
      ue::EnumValueName{cv::ButtonClickMethod::kDownAndUp, "DownAndUp"}};
};

template <>
struct cvap::ue::GameEnum<cvap::cv::ButtonTouchMethod> {
  static constexpr auto kName = "EButtonTouchMethod";
  static constexpr std::array kValues{
      ue::EnumValueName{cv::ButtonTouchMethod::kDownAndUp, "DownAndUp"}};
};

template <>
struct cvap::ue::GameEnum<cvap::cv::SlateVisibility> {
  static constexpr auto kName = "ESlateVisibility";
  static constexpr std::array kValues{
      ue::EnumValueName{cv::SlateVisibility::kVisible, "Visible"},
      ue::EnumValueName{cv::SlateVisibility::kSelfHitTestInvisible, "SelfHitTestInvisible"},
      ue::EnumValueName{cv::SlateVisibility::kHidden, "Hidden"},
      ue::EnumValueName{cv::SlateVisibility::kHitTestInvisible, "HitTestInvisible"}};
};

namespace cvap::cv {
#endif

// UMG's FAnchorData: Offsets (an FMargin: left, top, right, bottom; with autosize, the position
// in its first two) at 0x0, Anchors (minimum, maximum) at 0x10, Alignment at 0x20, 0x28 bytes:
// its reflected members in the Dumper-7 SDK of Steam 1.53.93354, which the mod's own type dump
// matches member for member (research/engine.md, "Type dump against the Dumper-7 SDK"). Resolve
// checks only the size; the label's placement in game (research/connection-ui.md, "Title screen
// label") confirms the order.
struct AnchorData {
  static constexpr std::string_view kName = "AnchorData";
  float left = 0, top = 0, right = 0, bottom = 0;
  float minimum_x = 0, minimum_y = 0, maximum_x = 0, maximum_y = 0;
  float alignment_x = 0, alignment_y = 0;
};

// The text block's style structs, copied from the version bar's label as they are.
struct SlateFontInfo {
  static constexpr std::string_view kName = "SlateFontInfo";
};
struct SlateColor {
  static constexpr std::string_view kName = "SlateColor";
};

// Made on first use and never destroyed (ue/declare.h). Every class is native (UMG, Engine and
// Extensions), loaded before the first tick (docs/standards/game-types.md).
struct UiTypes {
  ue::Declarations group{"title"};

  struct UIHelper : ue::Bind {
    explicit UIHelper(ue::Declarations& g) : Bind(g, "UIHelper") {}
    ue::StaticFunction<ue::Object(ue::Object)> get_ui_manager{
        *this, "GetUIManager", {"WorldContextObject"}};
  } ui_helper{group};

  struct UIManagerComponent : ue::Bind {
    explicit UIManagerComponent(ue::Declarations& g) : Bind(g, "UIManagerComponent") {}
    ue::MemberFunction<ue::Object(ue::FName)> get_menu{*this, "GetMenu", {"TargetMenuName"}};
  } ui_manager{group};

  struct UserWidget : ue::Bind {
    explicit UserWidget(ue::Declarations& g) : Bind(g, "UserWidget") {}
    ue::Field<ue::Object> widget_tree{*this, "WidgetTree"};
  } user_widget{group};

  struct WidgetTree : ue::Bind {
    explicit WidgetTree(ue::Declarations& g) : Bind(g, "WidgetTree") {}
    ue::Field<ue::Object> root_widget{*this, "RootWidget"};
  } widget_tree{group};

  struct Widget : ue::Bind {
    explicit Widget(ue::Declarations& g) : Bind(g, "Widget") {}
    ue::MemberFunction<void()> remove_from_parent{*this, "RemoveFromParent", {}};
  } widget{group};

  struct PanelWidget : ue::Bind {
    explicit PanelWidget(ue::Declarations& g) : Bind(g, "PanelWidget") {}
    ue::MemberFunction<int32_t()> get_children_count{*this, "GetChildrenCount", {}};
    ue::MemberFunction<ue::Object(int32_t)> get_child_at{*this, "GetChildAt", {"Index"}};
  } panel{group};

  struct CanvasPanel : ue::Bind {
    explicit CanvasPanel(ue::Declarations& g) : Bind(g, "CanvasPanel") {}
    ue::MemberFunction<ue::Object(ue::Object)> add_child_to_canvas{
        *this, "AddChildToCanvas", {"Content"}};
  } canvas{group};

  struct CanvasPanelSlot : ue::Bind {
    explicit CanvasPanelSlot(ue::Declarations& g) : Bind(g, "CanvasPanelSlot") {}
    ue::MemberFunction<void(AnchorData)> set_layout{*this, "SetLayout", {"InLayoutData"}};
    ue::MemberFunction<void(bool)> set_auto_size{*this, "SetAutoSize", {"InbAutoSize"}};
  } canvas_slot{group};

  struct TextBlock : ue::Bind {
    explicit TextBlock(ue::Declarations& g) : Bind(g, "TextBlock") {}
    ue::Field<ue::StructRef<SlateFontInfo>> font{*this, "Font"};
    ue::Field<ue::StructRef<SlateColor>> color{*this, "ColorAndOpacity"};
    ue::MemberFunction<void(ue::FText)> set_text{*this, "SetText", {"InText"}};
    ue::MemberFunction<void(ue::StructRef<SlateFontInfo>)> set_font{
        *this, "SetFont", {"InFontInfo"}};
    ue::MemberFunction<void(ue::StructRef<SlateColor>)> set_color{
        *this, "SetColorAndOpacity", {"InColorAndOpacity"}};
  } text_block{group};

  struct GameplayStatics : ue::Bind {
    explicit GameplayStatics(ue::Declarations& g) : Bind(g, "GameplayStatics") {}
    // Reflection names the second parameter Outer (Dumper-7 spells it Outer_0).
    ue::StaticFunction<ue::Object(ue::Class, ue::Object)> spawn_object{
        *this, "SpawnObject", {"ObjectClass", "Outer"}};
  } statics{group};

  // A release build can inherit a development panel across hot reload. Only
  // the class is needed there to identify the exact root before detaching it.
  static constexpr std::string_view kPanelBorder = "Border";
#ifndef CVAP_DEV
  ue::Bind border{group, kPanelBorder};
#else
  ue::Declarations panel_group{"connection panel"};
  struct Visibility : ue::Bind {
    explicit Visibility(ue::Declarations& g) : Bind(g, "Widget") {}
    ue::MemberFunction<void(SlateVisibility)> set_visibility{
        *this, "SetVisibility", {"InVisibility"}};
    ue::MemberFunction<void()> force_layout_prepass{*this, "ForceLayoutPrepass", {}};
    ue::MemberFunction<Vector2D()> get_desired_size{*this, "GetDesiredSize", {}};
  } visibility{panel_group};

  struct WidgetLayoutLibrary : ue::Bind {
    explicit WidgetLayoutLibrary(ue::Declarations& g) : Bind(g, "WidgetLayoutLibrary") {}
    ue::StaticFunction<Vector2D(ue::Object)> get_viewport_size{
        *this, "GetViewportSize", {"WorldContextObject"}};
    ue::StaticFunction<float(ue::Object)> get_viewport_scale{
        *this, "GetViewportScale", {"WorldContextObject"}};
  } layout{panel_group};

  ue::Declarations mouse_group{"menu mouse"};
  ue::Bind mouse_menu{mouse_group, "MenuBase"};
  ue::MemberFunction<bool()> mouse_enabled{mouse_menu, "IsEnableMouseEvent", {}};
  ue::MemberFunction<bool()> mouse_blocking{mouse_menu, "IsEnableMouseEventBlocking", {}};
  // Dev Settings only, while its dimmed view is open (research/connection-ui.md, "Native
  // source for the adapter": the down handlers test bEnableMouseEvent before dispatch).
  ue::MemberFunction<void(bool)> set_mouse_enabled{mouse_menu, "SetEnableMouseEvent", {"bEnable"}};
  ue::Bind mouse_widget{mouse_group, "Widget"};
  ue::MemberFunction<bool()> hovered{mouse_widget, "IsHovered", {}};

  ue::Bind scale_box{panel_group, "ScaleBox"};
  ue::Bind size_box{panel_group, "SizeBox"};
  ue::Bind piece{panel_group, "MenuPieceBase"};

  struct MenuBase : ue::Bind {
    explicit MenuBase(ue::Declarations& g) : Bind(g, "MenuBase") {}
    ue::MemberFunction<bool()> is_active{*this, "IsActive", {}};
    ue::MemberFunction<bool()> is_open{*this, "IsMenuOpen", {}};
    ue::MemberFunction<bool()> is_closing{*this, "IsMenuClosing", {}};
    ue::MemberFunction<bool()> is_opening{*this, "IsMenuOpening", {}};
    ue::MemberFunction<bool()> is_returning{*this, "IsMenuReturning", {}};
    ue::MemberFunction<bool()> is_visible{*this, "IsMenuVisible", {}};
    ue::MemberFunction<bool()> is_top{*this, "IsTopMenu", {}};
    ue::MemberFunction<ue::Object()> get_selected_menu_piece{*this, "GetSelectedMenuPiece", {}};
  } menu{panel_group};

  struct Content : ue::Bind {
    explicit Content(ue::Declarations& g) : Bind(g, "PanelWidget") {}
    ue::MemberFunction<ue::Object(ue::Object)> add_child{*this, "AddChild", {"Content"}};
  } content{panel_group};

  struct Border : ue::Bind {
    explicit Border(ue::Declarations& g) : Bind(g, kPanelBorder) {}
    ue::MemberFunction<void(LinearColor)> set_brush_color{*this, "SetBrushColor", {"InBrushColor"}};
    ue::MemberFunction<void(Margin)> set_padding{*this, "SetPadding", {"InPadding"}};
  } border{panel_group};

  // Both the Settings control and its editors check Widget.Slot (Steam 1.53.93354 UMG SDK,
  // research/connection-ui.md, "Dummy draft read"). The unmounted trial needs no input methods.
  ue::Declarations slot_group{"widget slot"};
  ue::Bind slot_widget{slot_group, "Widget"};
  ue::Field<ue::Object> widget_slot{slot_widget, "Slot"};

  // Steam 1.53.93354 UMG and Engine SDK (research/connection-ui.md, "Settings control").
  // Separate, so a missing member leaves the passive Stats card intact. The control also
  // needs mouse_group's IsHovered and the inventory cursor's by-name setter.
  ue::Declarations settings_group{"Settings control"};
  struct SettingsWidget : ue::Bind {
    explicit SettingsWidget(ue::Declarations& g) : Bind(g, "Widget") {}
    ue::MemberFunction<bool()> captured{*this, "HasMouseCapture", {}};
    ue::MemberFunction<bool()> focused{*this, "HasAnyUserFocus", {}};
    ue::MemberFunction<Geometry()> geometry{*this, "GetCachedGeometry", {}};
  } settings_widget{settings_group};

  struct SettingsSlot : ue::Bind {
    explicit SettingsSlot(ue::Declarations& g) : Bind(g, "CanvasPanelSlot") {}
    ue::MemberFunction<void(int32_t)> set_order{*this, "SetZOrder", {"InZOrder"}};
    ue::MemberFunction<int32_t()> order{*this, "GetZOrder", {}};
  } settings_slot{settings_group};

  struct CheckBox : ue::Bind {
    explicit CheckBox(ue::Declarations& g) : Bind(g, "CheckBox") {}
    ue::Field<bool> focusable{*this, "IsFocusable"};
    ue::MemberFunction<bool()> pressed{*this, "IsPressed", {}};
    ue::MemberFunction<bool()> checked{*this, "IsChecked", {}};
  } checkbox{settings_group};

  struct Button : ue::Bind {
    explicit Button(ue::Declarations& g) : Bind(g, "Button") {}
    ue::Field<bool> focusable{*this, "IsFocusable"};
    ue::MemberFunction<void(LinearColor)> set_background{
        *this, "SetBackgroundColor", {"InBackgroundColor"}};
  } button{settings_group};

  // Separate from the read-only preview. Steam 1.53.93354 UMG SDK, Button and Widget.
  ue::Declarations actions_group{"Settings actions"};
  struct ActionButton : ue::Bind {
    explicit ActionButton(ue::Declarations& g) : Bind(g, "Button") {}
    ue::Field<ButtonClickMethod> click_method{*this, "ClickMethod"};
    ue::Field<ButtonTouchMethod> touch_method{*this, "TouchMethod"};
    ue::MemberFunction<void(ButtonClickMethod)> set_click{
        *this, "SetClickMethod", {"InClickMethod"}};
    ue::MemberFunction<void(ButtonTouchMethod)> set_touch{
        *this, "SetTouchMethod", {"InTouchMethod"}};
  } action_button{actions_group};
  struct ActionWidget : ue::Bind {
    explicit ActionWidget(ue::Declarations& g) : Bind(g, "Widget") {}
    ue::MemberFunction<bool()> enabled{*this, "GetIsEnabled", {}};
    ue::MemberFunction<SlateVisibility()> visible{*this, "GetVisibility", {}};
  } action_widget{actions_group};

  struct SlateLibrary : ue::Bind {
    explicit SlateLibrary(ue::Declarations& g) : Bind(g, "SlateBlueprintLibrary") {}
    ue::StaticFunction<Vector2D(Geometry)> local_size{*this, "GetLocalSize", {"Geometry"}};
    ue::StaticFunction<void(ue::Object, Geometry, Vector2D, ue::Out<Vector2D>, ue::Out<Vector2D>)>
        to_viewport{*this,
                    "LocalToViewport",
                    {"WorldContextObject", "Geometry", "LocalCoordinate", "PixelPosition",
                     "ViewportPosition"}};
  } slate{settings_group};
#endif
};

[[nodiscard]] UiTypes& Ui();

#ifdef CVAP_DEV
enum class MenuRead : uint8_t { kPreview, kDiagnostic };

// The active field menu (WDT_FieldMenu_C), or none while it is closed. Automatic previews keep
// waiting when the stock tree is between owners. Diagnostics must distinguish this from a valid
// manager reporting that the menu is closed.
[[nodiscard]] Result<ue::Object> FieldMenu(ue::GameThread thread, MenuRead purpose);
#endif

// The first widget under `root`, itself included, that `wanted` accepts, breadth first through
// the panels; empty if there is none.
template <typename Wanted>
[[nodiscard]] ue::Object FindWidget(ue::GameThread game_thread, ue::Object root, std::size_t limit,
                                    Wanted wanted) {
  const UiTypes& types = Ui();
  if (!root) return {};
  std::vector<ue::Object> widgets{root};
  for (std::size_t next = 0; next < widgets.size() && widgets.size() <= limit; ++next) {
    const ue::Object widget = widgets[next];
    if (!widget) continue;
    if (wanted(widget)) return widget;
    if (!types.panel.Is(widget)) continue;
    const int32_t count = types.panel.get_children_count.Call(game_thread, widget);
    for (int32_t i = 0; i < count && widgets.size() < limit; ++i) {
      widgets.push_back(types.panel.get_child_at.Call(game_thread, widget, i));
    }
  }
  return {};
}

}  // namespace cvap::cv

#endif  // SRC_CV_INTERNAL_CV_UI_H_
