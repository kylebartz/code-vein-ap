// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/connection_panel.h"

#include <cstdint>
#include <expected>
#include <mutex>
#include <string>
#include <utility>
#include <variant>

#include "ap/connection_menu.h"
#include "ap/inventory_menu.h"
#include "ap/menu_actions.h"
#include "ap/runtime.h"
#include "ap/save_binding.h"
#include "base/error.h"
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

InventoryDialog::InventoryDialog(ue::GameThread thread, std::uint64_t owner)
    : attachment_(Generation()), shown_(ReadMenuIdentity(thread)), menu_(owner, shown_) {
  static_cast<void>(Refresh(thread, owner, Retry::kUnknown));
}

MenuEffect InventoryDialog::Refresh(ue::GameThread thread, std::uint64_t owner, Retry retry) {
  thread.Check();
  if (Generation() != attachment_) return menu_.Refresh(0, {}, "Unavailable", retry);
  // MenuServerStatus already checks the carrier. Read it again only when we
  // need to distinguish a changed character from a temporarily unavailable link.
  if (const auto* bound = std::get_if<BoundCharacter>(&shown_)) {
    const auto status = MenuServerStatus(thread, *bound);
    if (status != "Unavailable") return menu_.Refresh(owner, shown_, status, retry);
  }
  return menu_.Refresh(owner, ReadMenuIdentity(thread), "Unavailable", retry);
}

Result<MenuEffect> InventoryDialog::Submit(ue::GameThread thread, std::uint64_t owner,
                                           MenuTicket ticket, MenuEdits edits, Retry retry) {
  const auto refreshed = Refresh(thread, owner, retry);
  if (refreshed.clear_drafts) return refreshed;

  const auto* bound = std::get_if<BoundCharacter>(&shown_);
  if (bound == nullptr) return refreshed;
  auto effect = menu_.Take(ticket);
  if (!effect.action) return effect;

  // Only a bound character can generate a request. Pass the original snapshot so the
  // request API can independently check the carrier immediately before dispatch.
  const auto result = *effect.action == MenuTarget::kDisconnect
                          ? RequestMenuDisconnect(thread, *bound)
                          : RequestMenuConnection(thread, *bound, std::move(edits.server),
                                                  std::move(edits.password));
  // A completed handoff says nothing about the network outcome. The client reports
  // it asynchronously. Never display transport or editor text as a dialog error.
  menu_.Finish(ticket, result ? MenuResult::kAccepted : MenuResult::kRejected);
  if (!result) return std::unexpected(result.error());
  return effect;
}

cv::PanelCaption ReadStatsPreview(ue::GameThread game_thread) {
  return ReadCaption(game_thread, true);
}

cv::PanelCaption ReadConnectionPanelText(ue::GameThread game_thread) {
  return ReadCaption(game_thread, false);
}

}  // namespace cvap::ap
