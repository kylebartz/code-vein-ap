// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/connection_panel.h"

#include <string>
#include <variant>

#include "ap/connection_menu.h"
#include "cv/connection_panel.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::ap {

cv::PanelCaption ReadConnectionPanelText(ue::GameThread game_thread) {
  const MenuIdentity identity = ReadMenuIdentity(game_thread);
  if (const auto* bound = std::get_if<BoundCharacter>(&identity)) {
    return {.text = u"Archipelago\nSlot name   " + ue::ToUtf16(bound->slot_name) + u"\nSeed   " +
                    ue::ToUtf16(bound->seed),
            .current = [shown = *bound](ue::GameThread thread) {
              const auto current = ReadMenuIdentity(thread);
              const auto* active = std::get_if<BoundCharacter>(&current);
              return active && active->save_id == shown.save_id && active->seed == shown.seed &&
                     active->slot_name == shown.slot_name;
            }};
  }
  if (std::holds_alternative<UnboundCharacter>(identity)) {
    return {.text = u"Archipelago\nUnbound", .current = [](ue::GameThread thread) {
              return std::holds_alternative<UnboundCharacter>(ReadMenuIdentity(thread));
            }};
  }
  return {.text = u"Archipelago\nUnverified", .current = {}};
}

}  // namespace cvap::ap
