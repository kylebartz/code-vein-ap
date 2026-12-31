// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The stock inventory's cursor ownership, development builds only. The UI manager hides the
// cursor and applies GameOnly after its idle timeout unless the top input listener is a MenuBase
// with bAlwaysShowMouseCursor (Steam 1.53.93354, research/connection-ui.md, "Stock cursor
// ownership"). These calls read and set that flag on one live field menu and nothing else: the
// manager keeps its request count, timeouts and input modes, and still closes the menu.
#ifndef SRC_CV_INTERNAL_CV_INVENTORY_CURSOR_H_
#define SRC_CV_INTERNAL_CV_INVENTORY_CURSOR_H_

#include <string_view>

#include "base/error.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

// Steam 1.53.93354: BP_FieldMenuUIComponent.Open requests this class with ShowCursor true
// (research/connection-ui.md, "Stock mouse evidence").
inline constexpr std::string_view kFieldMenu = "WDT_FieldMenu_C";

[[nodiscard]] ue::Declarations& InventoryCursorDeclarations();

// Whether `field_menu`, a live WDT_FieldMenu_C instance, is the input controller's top listener
// now. An absent or different listener yields false. An invalid menu or game instance fails.
[[nodiscard]] Result<bool> OwnsInventoryInput(ue::GameThread thread, ue::Object field_menu);

// The menu's bAlwaysShowMouseCursor, read from the field and from IsAlwaysShowMouseCursor, which
// must agree. Ownership isn't required, so it can be read after the menu closes.
[[nodiscard]] Result<bool> InventoryCursor(ue::GameThread thread, ue::Object field_menu);

// Sets only this menu's bAlwaysShowMouseCursor through the reflected by-name setter, then reads
// it back. Enabling requires the menu to own input; disabling doesn't, so the flag can be
// cleared on close or unload. Fails if the readback doesn't show the requested value.
[[nodiscard]] Result<void> SetInventoryCursor(ue::GameThread thread, ue::Object field_menu,
                                              bool enabled);

// KismetSystemLibrary.SetBoolPropertyByName from this module's declarations, shared with the
// Settings control. Fails unless they resolved. The setter writes the first bool of that name in
// the object's class or its bases and can return without writing: callers read the field back.
[[nodiscard]] Result<void> SetBoolPropertyByName(ue::GameThread thread, ue::Object object,
                                                 ue::FName name, bool value);

}  // namespace cvap::cv
#endif  // SRC_CV_INTERNAL_CV_INVENTORY_CURSOR_H_
