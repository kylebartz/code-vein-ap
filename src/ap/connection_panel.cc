// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/connection_panel.h"

#include <algorithm>
#include <cstdint>
#include <expected>
#include <mutex>
#include <optional>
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
#include "cv/pointer_receiver.h"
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

// Volatile stores, so the wipe of a string about to be freed is not optimized away.
void Wipe(std::string& text) {
  std::fill_n(static_cast<volatile char*>(text.data()), text.size(), '\0');
  text.clear();
}

void Wipe(MenuEdits& edits) {
  Wipe(edits.server);
  Wipe(edits.password);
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
  const auto* bound = std::get_if<BoundCharacter>(&shown_);
  if (refreshed.clear_drafts || bound == nullptr) {
    Wipe(edits);
    return refreshed;
  }
  auto effect = menu_.Take(ticket);
  if (!effect.action || *effect.action == MenuTarget::kDisconnect) Wipe(edits);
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

namespace {

MenuTarget Target(cv::PointerHit hit) {
  if (hit.control == 0) return hit.modal ? MenuTarget::kDimmer : MenuTarget::kInventory;
  if (hit.control > SettingsControl(MenuTarget::kDimmer)) return MenuTarget::kDimmer;
  return static_cast<MenuTarget>(hit.control - 1);
}

// The configured endpoint, copied for one request. Never logged or displayed.
Result<void> ReadConfigured(ue::GameThread /*thread*/, MenuEdits& edits) {
  auto& state = runtime::State();
  const std::scoped_lock lock(state.mutex);
  if (!state.connection || state.connection->server.empty()) return Fail("no configured server");
  edits = {.server = state.connection->server, .password = state.connection->password};
  return {};
}

bool ConfiguredPresent() {
  auto& state = runtime::State();
  const std::scoped_lock lock(state.mutex);
  return state.connection && !state.connection->server.empty();
}

}  // namespace

SettingsSession::SettingsSession(ue::GameThread thread, cv::PointerOwner owner, ReadEdits read,
                                 bool present)
    : owner_(owner),
      read_(std::move(read)),
      present_(present),
      mouse_(owner),
      dialog_(thread, owner.generation) {
  // The configured reader needs no draft: its presence is the config's.
  if (!read_) {
    read_ = &ReadConfigured;
    present_ = ConfiguredPresent();
  }
  if (mouse_.Retired()) Retire(thread);
}

bool SettingsSession::Present() const { return present_; }

// Only Connect and Reconnect carry drafts. A Disconnect never reads or clears them.
Result<void> SettingsSession::Read(ue::GameThread thread, MenuTarget target, MenuEdits& edits) {
  if (target != MenuTarget::kConnect && target != MenuTarget::kReconnect) return {};
  auto read = read_(thread, edits);
  if (!read) Wipe(edits);
  return read;
}

// Discrete pointer edges only: the carrier is never read per frame.
void SettingsSession::Refresh(ue::GameThread thread, Retry retry) {
  if (mouse_.Retired()) {
    Retire(thread);
    return;
  }
  static_cast<void>(dialog_.Refresh(thread, owner_.generation, retry));
}

// Generation zero retires the policy for good. Held releases still reach it.
void SettingsSession::Retire(ue::GameThread thread) {
  if (std::exchange(retired_, true)) return;
  static_cast<void>(dialog_.Refresh(thread, 0, Retry::kUnknown));
}

cv::PointerReply SettingsSession::Down(ue::GameThread thread, cv::PointerButton button,
                                       cv::PointerHit hit, Retry retry) {
  const auto reply = mouse_.Down(button, hit);
  // The receiver retires on another owner even for a stock edge.
  if (mouse_.Retired()) Retire(thread);
  auto& menu = dialog_.Input();
  const InventoryFocus original{.selection = owner_.selection, .focus = owner_.focus};
  // A stock press still owes the policy its release, so a drag into a control stays stock.
  if (!reply.consumed) {
    static_cast<void>(menu.Press(MenuTarget::kInventory, original));
    return reply;
  }
  if (reply.action != cv::PointerAction::kPress) return reply;
  Refresh(thread, retry);
  static_cast<void>(menu.Press(Target(hit), original));
  return reply;
}

SettingsReply SettingsSession::Up(ue::GameThread thread, cv::PointerButton button,
                                  cv::PointerHit hit, bool captured, Retry retry) {
  SettingsReply reply{.pointer = mouse_.Up(button, hit, captured), .request = {}};
  if (mouse_.Retired()) Retire(thread);
  auto& menu = dialog_.Input();
  if (!reply.pointer.consumed) {
    static_cast<void>(menu.Release(MenuTarget::kInventory));
    return reply;
  }
  // Off target, after capture loss or a mixed gesture: the press ends with no activation.
  if (reply.pointer.action == cv::PointerAction::kCancel) {
    static_cast<void>(menu.Release(MenuTarget::kDimmer));
    return reply;
  }
  if (reply.pointer.action != cv::PointerAction::kRelease) return reply;

  Refresh(thread, retry);
  const auto target = Target(hit);
  const auto effect = menu.Release(target);
  if (effect.ticket) {
    // The ticket is always submitted, so a failed read still ends in the fixed rejection.
    // Submit owns the edits from here and wipes any it doesn't hand over. The pointer
    // effects stand whatever the request does.
    MenuEdits edits;
    const auto read = Read(thread, target, edits);
    const auto submitted =
        dialog_.Submit(thread, owner_.generation, *effect.ticket, std::move(edits), retry);
    if (!read) {
      reply.request = read;
    } else if (!submitted) {
      reply.request = std::unexpected(submitted.error());
    }
  }
  menu.SetServerPresent(Present());
  return reply;
}

void SettingsSession::CaptureLost(ue::GameThread thread) {
  mouse_.CaptureLost();
  if (mouse_.Retired()) Retire(thread);
}

void SettingsSession::Stop(ue::GameThread thread) {
  mouse_.Stop();
  Retire(thread);
}

cv::PanelCaption ReadStatsPreview(ue::GameThread game_thread) {
  return ReadCaption(game_thread, true);
}

cv::PanelCaption ReadConnectionPanelText(ue::GameThread game_thread) {
  return ReadCaption(game_thread, false);
}

}  // namespace cvap::ap
