// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/inventory_cursor.h"

#include <cstdint>
#include <expected>
#include <optional>

#include "base/error.h"
#include "cv/connection_panel.h"
#include "cv/instance.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {
namespace {

// Made on first use and never destroyed (ue/declare.h). Steam SDK Extensions.MenuBase and
// BaseInputController, Engine.KismetSystemLibrary.
struct CursorTypes {
  ue::Declarations group{"inventory cursor"};

  struct MenuBase : ue::Bind {
    explicit MenuBase(ue::Declarations& g) : Bind(g, "MenuBase") {}
    ue::Field<bool> always_show{*this, "bAlwaysShowMouseCursor"};
    ue::MemberFunction<bool()> is_always_show{*this, "IsAlwaysShowMouseCursor", {}};
  } menu{group};

  struct BaseInputController : ue::Bind {
    explicit BaseInputController(ue::Declarations& g) : Bind(g, "BaseInputController") {}
    ue::StaticFunction<ue::Object(ue::Object)> top_listener{
        *this, "GetTopListenerObject", {"WorldContext"}};
  } input{group};

  struct KismetSystemLibrary : ue::Bind {
    explicit KismetSystemLibrary(ue::Declarations& g) : Bind(g, "KismetSystemLibrary") {}
    ue::StaticFunction<void(ue::Object, ue::FName, bool)> set_bool{
        *this, "SetBoolPropertyByName", {"Object", "PropertyName", "Value"}};
  } kismet{group};
};

CursorTypes& Types() {
  static auto& types = *new CursorTypes;
  return types;
}

// The setter looks the name up from the instance's own class and writes the first bool it finds
// (Steam 1.53.93354 SetBoolPropertyByName, research/connection-ui.md). Require that to be
// MenuBase's own whole-byte bool, the byte IsAlwaysShowMouseCursor returns.
[[nodiscard]] Result<void> CheckField(ue::Object field_menu) {
  const auto& field = Types().menu.always_show;
  const ue::Property found(field.Found().Address());
  const ue::PropertyInfo info = ue::Describe(found);
  if (ue::Outer(field.Found()) != Types().menu.Type() || info.type != "BoolProperty" ||
      info.size != 1 || info.array_dim != 1 || info.bit_mask != 0xFF) {
    return Fail("bAlwaysShowMouseCursor is not MenuBase's own bool");
  }
  const std::optional<ue::PropertyInfo> seen =
      ue::FindProperty(ue::ClassOf(field_menu), field.Name());
  if (!seen || seen->field != found) return Fail("the field menu shadows bAlwaysShowMouseCursor");
  return {};
}

// O(1): sampled on every settled menu tick, so no property walk here.
[[nodiscard]] Result<void> CheckMenu(ue::GameThread thread, ue::Object field_menu) {
  if (const auto ready = Types().group.Ready(); !ready) return ready;
  if (!field_menu || ue::LiveObject(thread, field_menu.Address()) != field_menu ||
      ue::IsTemplate(field_menu) || !Types().menu.Is(field_menu) ||
      ue::ClassName(field_menu) != kFieldMenu) {
    return Fail("not a live field menu");
  }
  return {};
}

// For reads and writes of the flag, once per ownership change or command.
[[nodiscard]] Result<void> CheckOwner(ue::GameThread thread, ue::Object field_menu) {
  if (const auto menu = CheckMenu(thread, field_menu); !menu) return menu;
  return CheckField(field_menu);
}

[[nodiscard]] Result<bool> ReadCursor(ue::GameThread thread, ue::Object field_menu) {
  const auto& menu = Types().menu;
  const bool field = menu.always_show.Read(field_menu);
  if (menu.is_always_show.Call(thread, field_menu) != field) {
    return Fail("the cursor flag and its getter disagree");
  }
  return field;
}

[[nodiscard]] Result<bool> IsTopListener(ue::GameThread thread, ue::Object field_menu) {
  const auto instance = GameInstance(thread);
  if (!instance) return std::unexpected(instance.error());
  if (!*instance || ue::LiveObject(thread, instance->Address()) != *instance ||
      ue::IsTemplate(*instance)) {
    return Fail("no live game instance for input");
  }
  return Types().input.top_listener.Call(thread, *instance) == field_menu;
}

}  // namespace

bool InventoryCursorState::Busy(ue::GameThread thread) const {
  return changed_ && held_.Busy(thread);
}

bool InventoryOwner::Busy(ue::GameThread thread) const {
  return !ue::StillAt(thread, menu_index, menu) &&
         (menu_index < 0 || menu_index >= ue::detail::ObjectCount() ||
          ue::detail::ObjectAt(menu_index) == menu);
}

Result<void> InventoryOwner::ChangeCursor(ue::GameThread thread, bool enabled) const {
  // StillAt excludes both busy and dead objects. Only a different occupant
  // proves this slot no longer needs cleanup. Never read a busy menu's name.
  if (Busy(thread)) {
    return Fail("inventory cursor owner temporarily unavailable");
  }
  const auto live = ue::StillAt(thread, menu_index, menu);
  if (!live || ue::NameOf(live) != name) {
    if (enabled) return Fail("inventory owner changed before enabling the cursor");
    return {};
  }
  return SetInventoryCursor(thread, menu, enabled);
}

ue::Declarations& InventoryCursorDeclarations() { return Types().group; }

Result<void> SetBoolPropertyByName(ue::GameThread thread, ue::Object object, ue::FName name,
                                   bool value) {
  if (const auto ready = Types().group.Ready(); !ready) return ready;
  Types().kismet.set_bool.Call(thread, object, name, value);
  return {};
}

Result<bool> OwnsInventoryInput(ue::GameThread thread, ue::Object field_menu) {
  if (const auto owner = CheckMenu(thread, field_menu); !owner) {
    return std::unexpected(owner.error());
  }
  return IsTopListener(thread, field_menu);
}

Result<bool> InventoryCursor(ue::GameThread thread, ue::Object field_menu) {
  if (const auto owner = CheckOwner(thread, field_menu); !owner) {
    return std::unexpected(owner.error());
  }
  return ReadCursor(thread, field_menu);
}

Result<void> SetInventoryCursor(ue::GameThread thread, ue::Object field_menu, bool enabled) {
  if (const auto owner = CheckOwner(thread, field_menu); !owner) return owner;
  const auto before = ReadCursor(thread, field_menu);
  if (!before) return std::unexpected(before.error());
  if (enabled) {
    const auto top = IsTopListener(thread, field_menu);
    if (!top) return std::unexpected(top.error());
    if (!*top) return Fail("the field menu does not own input");
  }
  if (*before == enabled) return {};

  const auto& field = Types().menu.always_show;
  Types().kismet.set_bool.Call(thread, field_menu, ue::NameOf(field.Found()), enabled);

  const auto after = ReadCursor(thread, field_menu);
  if (!after) return std::unexpected(after.error());
  if (*after != enabled) return Fail("the cursor flag was not written");
  return {};
}

}  // namespace cvap::cv
