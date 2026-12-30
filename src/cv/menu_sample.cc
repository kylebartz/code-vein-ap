// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/menu_sample.h"

#include <algorithm>
#include <expected>
#include <string_view>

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

using Selection = MenuSample::Selection;

// Static queries dispatch on their class default objects. Resolution checks signatures
// separately from the receiver, which can be absent even in a ready group.
bool StaticQueriesReady(ue::GameThread thread, const ue::Declarations& group) {
  if (!group.Ready()) return false;
  return std::ranges::all_of(group.Binds(), [thread](const ue::Bind* type) {
    return static_cast<bool>(ue::LiveObject(thread, type->DefaultObject().Address()));
  });
}

// Cooked menu names, classes and wrap endpoints on Steam 1.53.93354
// (research/connection-ui.md, "Stock traversal" and "Stock keyboard evidence").
constexpr std::string_view kFieldClass = "WDT_FieldMenu_C";
constexpr std::string_view kStatusClass = "WDT_StatusMenuPage_C";

Selection ReadSelection(ue::GameThread thread, ue::Object menu, ue::Object tree) {
  const auto& ui = Ui();
  const auto piece = ui.menu.get_selected_menu_piece.Call(thread, menu);
  if (!piece) return Selection::kNone;
  if (!ue::LiveObject(thread, piece.Address()) || !ui.piece.Is(piece) || ue::Outer(piece) != tree) {
    return Selection::kUnreadable;
  }
  const auto type = ue::ClassName(piece);
  const auto name = ue::ObjectName(piece);
  if (type.empty() || name.empty()) return Selection::kUnreadable;
  if (type != "WDT_FieldMenuMainItem_C") return Selection::kOther;
  if (name == "FieldMenu02_Status") return Selection::kStatus;
  if (name == "FieldMenu02_07") return Selection::kExit;
  return Selection::kOther;
}

bool Settled(const MenuReading& menu) {
  return menu.active && menu.open && menu.visible && menu.top && !menu.opening && !menu.closing &&
         !menu.returning;
}

MenuReading ReadMenu(ue::GameThread thread, ue::Object manager, ue::FName name,
                     std::string_view expected_class, Selection* selection) {
  const auto& ui = Ui();
  const auto menu = ui.ui_manager.get_menu.Call(thread, manager, name);
  if (!menu) return {.state = MenuReading::State::kAbsent};
  if (!ue::LiveObject(thread, menu.Address()) || !ui.menu.Is(menu) || !ui.user_widget.Is(menu) ||
      ue::ClassName(menu) != expected_class) {
    return {};
  }
  const auto tree = ui.user_widget.widget_tree.Read(menu);
  if (!ue::LiveObject(thread, tree.Address()) || !ui.widget_tree.Is(tree) ||
      ue::Outer(tree) != menu) {
    return {};
  }

  const MenuReading reading{.state = MenuReading::State::kPresent,
                            .active = ui.menu.is_active.Call(thread, menu),
                            .open = ui.menu.is_open.Call(thread, menu),
                            .visible = ui.menu.is_visible.Call(thread, menu),
                            .top = ui.menu.is_top.Call(thread, menu),
                            .opening = ui.menu.is_opening.Call(thread, menu),
                            .closing = ui.menu.is_closing.Call(thread, menu),
                            .returning = ui.menu.is_returning.Call(thread, menu)};
  if (selection != nullptr && Settled(reading)) *selection = ReadSelection(thread, menu, tree);
  return reading;
}

}  // namespace

Result<MenuSample> ReadMenuSample(ue::GameThread game_thread) {
  if (!StaticQueriesReady(game_thread, OnlineDeclarations()) ||
      !StaticQueriesReady(game_thread, SessionDeclarations())) {
    return Fail("session declarations unavailable");
  }
  // GameInstance errors can contain object paths. Check the same root immediately before
  // the guard on this game thread so only the session refusal reaches the command.
  const auto instance = GameInstance(game_thread);
  if (!instance || !ue::LiveObject(game_thread, instance->Address())) {
    return Fail("game instance unavailable");
  }
  if (!FlowDeclarations().Ready()) return Fail("field declarations unavailable");
  const auto ready = RequireOfflineField(game_thread);
  if (!ready) return std::unexpected(ready.error());

  const auto& ui = Ui();
  if (!ui.group.Ready() || !ui.panel_group.Ready() ||
      !StaticQueriesReady(game_thread, NameDeclarations()) ||
      !ue::LiveObject(game_thread, ui.ui_helper.DefaultObject().Address())) {
    return Fail("menu declarations unavailable");
  }
  const auto manager = ui.ui_helper.get_ui_manager.Call(game_thread, *instance);
  if (!ue::LiveObject(game_thread, manager.Address()) || !ui.ui_manager.Is(manager)) {
    return Fail("menu manager unavailable");
  }

  const auto field = StringToName(game_thread, u"FieldMenu");
  const auto status = StringToName(game_thread, u"Status");
  if (!field || !status || field->Text() != "FieldMenu" || status->Text() != "Status") {
    return Fail("menu names unavailable");
  }
  MenuSample sample;
  sample.field = ReadMenu(game_thread, manager, *field, kFieldClass, &sample.selection);
  sample.status = ReadMenu(game_thread, manager, *status, kStatusClass, nullptr);
  return sample;
}

}  // namespace cvap::cv
