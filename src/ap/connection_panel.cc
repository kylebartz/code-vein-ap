// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/connection_panel.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <variant>

#include "ap/connection_menu.h"
#include "ap/inventory_menu.h"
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

struct Badge {
  const char16_t* label;
  cv::PanelTint tint;
};

Badge PreviewBadge(ue::GameThread thread, const BoundCharacter& bound) {
  using enum cv::PanelTint;
  const auto link = MenuServerStatus(thread, bound);
  switch (InventoryLinkStatus(link, Retry::kUnknown)) {
    case InventoryStatus::kOnline:
      return {.label = u"Online", .tint = kGreen};
    case InventoryStatus::kConnecting:
      return {.label = u"Connecting", .tint = kYellow};
    case InventoryStatus::kOffline:
      return {.label = u"Offline", .tint = kRed};
    case InventoryStatus::kRetryUnknown:
    case InventoryStatus::kUnavailable:
      return {.label = u"Unavailable", .tint = kNeutral};
  }
  return {.label = u"Unavailable", .tint = kNeutral};
}

cv::PanelCaption ReadCaption(ue::GameThread game_thread, bool preview) {
  const auto held = [generation = Generation(), ready = Ready(game_thread)](ue::GameThread thread) {
    return Ready(thread) == ready && Generation() == generation;
  };

  const MenuIdentity identity = ReadMenuIdentity(game_thread);
  if (const auto* bound = std::get_if<BoundCharacter>(&identity)) {
    const auto badge = preview ? PreviewBadge(game_thread, *bound)
                               : Badge{.label = u"", .tint = cv::PanelTint::kNeutral};
    std::u16string text = u"Archipelago";
    if (preview) {
      text += u"   ·   ";
      text += badge.label;
      text += u"    |    Slot   ";
    } else {
      text += u"\nSlot name   ";
    }
    text += ue::ToUtf16(bound->slot_name) + u"\nSeed   " + ue::ToUtf16(bound->seed);
    if (!preview && Configured()) {
      text += u"\nServer at open   " + ue::ToUtf16(MenuServerStatus(game_thread, *bound));
    }

    return {
        .text = std::move(text),
        .tint = badge.tint,
        .current = [shown = *bound](ue::GameThread thread) { return MatchesPanel(thread, shown); },
        .held = held};
  }

  if (preview) return {};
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

}  // namespace

cv::PanelCaption ReadStatsPreview(ue::GameThread game_thread) {
  return ReadCaption(game_thread, true);
}

cv::PanelCaption ReadConnectionPanelText(ue::GameThread game_thread) {
  return ReadCaption(game_thread, false);
}

}  // namespace cvap::ap
