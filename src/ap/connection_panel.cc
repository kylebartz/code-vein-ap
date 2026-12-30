// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/connection_panel.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <variant>

#include "ap/connection_menu.h"
#include "ap/menu_actions.h"
#include "ap/runtime.h"
#include "ap/save_binding.h"
#include "cv/connection_panel.h"
#include "cv/flow.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::ap {

namespace {

uint64_t Generation() {
  auto& state = runtime::State();
  const std::scoped_lock lock(state.mutex);
  return state.identity_generation;
}

bool Ready(ue::GameThread thread) { return !cv::AtTitle(thread) && CharacterReady(thread); }

}  // namespace

cv::PanelCaption ReadConnectionPanelText(ue::GameThread game_thread) {
  const auto held = [generation = Generation(), ready = Ready(game_thread)](ue::GameThread thread) {
    return Ready(thread) == ready && Generation() == generation;
  };
  const MenuIdentity identity = ReadMenuIdentity(game_thread);
  if (const auto* bound = std::get_if<BoundCharacter>(&identity)) {
    auto text = u"Archipelago\nSlot name   " + ue::ToUtf16(bound->slot_name) + u"\nSeed   " +
                ue::ToUtf16(bound->seed);
    if (Configured()) {
      text += u"\nServer at open   " + ue::ToUtf16(MenuServerStatus(game_thread, *bound));
    }
    return {.text = std::move(text),
            .current =
                [shown = *bound](ue::GameThread thread) {
                  const auto current = ReadMenuIdentity(thread);
                  const auto* active = std::get_if<BoundCharacter>(&current);
                  return active != nullptr && active->slot == shown.slot &&
                         active->save_id == shown.save_id && active->seed == shown.seed &&
                         active->slot_name == shown.slot_name;
                },
            .held = held};
  }
  if (std::holds_alternative<UnboundCharacter>(identity)) {
    return {.text = u"Archipelago\nUnbound",
            .current =
                [](ue::GameThread thread) {
                  return std::holds_alternative<UnboundCharacter>(ReadMenuIdentity(thread));
                },
            .held = held};
  }
  return {.text = u"Archipelago\nUnverified", .current = {}, .held = held};
}

}  // namespace cvap::ap
