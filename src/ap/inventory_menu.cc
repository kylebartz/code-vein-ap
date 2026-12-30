// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/inventory_menu.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

#include "ap/connection_menu.h"

namespace cvap::ap {
namespace {

using enum MenuTarget;

bool SameCharacter(const MenuIdentity& shown, const MenuIdentity& current) {
  const auto* left = std::get_if<BoundCharacter>(&shown);
  const auto* right = std::get_if<BoundCharacter>(&current);
  if (left == nullptr || right == nullptr) return shown.index() == current.index();
  return left->seed == right->seed && left->slot_name == right->slot_name &&
         left->slot == right->slot && left->save_id == right->save_id;
}

bool HasLinkStatus(InventoryStatus status) {
  return status != InventoryStatus::kUnavailable && status != InventoryStatus::kRetryUnknown;
}

void ShowStatus(InventoryView& view, InventoryStatus status) {
  switch (status) {
    case InventoryStatus::kOnline:
      view.status = "AP Online";
      view.color = "green";
      return;
    case InventoryStatus::kConnecting:
      view.status = "AP Connecting";
      view.color = "yellow";
      return;
    case InventoryStatus::kOffline:
      view.status = "AP Offline";
      view.color = "red";
      return;
    case InventoryStatus::kRetryUnknown:
    case InventoryStatus::kUnavailable:
      view.status = "AP Unavailable";
      view.color = "neutral";
      return;
  }
}

}  // namespace

// MenuServerStatus cannot distinguish stopped from between attempts.
InventoryStatus InventoryLinkStatus(std::string_view link, Retry retry) {
  if (link == "Connected") return InventoryStatus::kOnline;
  if (link == "Connecting") return InventoryStatus::kConnecting;
  if (link == "Connection refused") return InventoryStatus::kOffline;
  if (link == "Disconnected") {
    if (retry == Retry::kRetrying) return InventoryStatus::kConnecting;
    if (retry == Retry::kStopped) return InventoryStatus::kOffline;
    return InventoryStatus::kRetryUnknown;
  }
  return InventoryStatus::kUnavailable;
}

std::string_view InventoryPrefill(std::string_view verified_endpoint) {
  auto host = verified_endpoint;
  if (host.starts_with("ws://")) {
    host.remove_prefix(5);
  } else if (host.starts_with("wss://")) {
    host.remove_prefix(6);
  }
  auto colon = host.find(':');
  if (colon != std::string_view::npos) {
    auto port = host.substr(colon + 1);
    if (port.empty() || port.find_first_not_of("0123456789") != std::string_view::npos) return {};
    host = host.substr(0, colon);
  }
  constexpr auto kHost = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-";
  if (host.empty() || host.find_first_not_of(kHost) != std::string_view::npos) return {};
  return verified_endpoint;
}

InventoryMenu::InventoryMenu(std::uint64_t generation, MenuIdentity shown)
    : generation_(generation), shown_(generation != 0 ? std::move(shown) : MenuIdentity{}) {}

void InventoryMenu::ResetDialog() {
  focus_ = kInventory;
  server_present_ = false;
  error_ = {};
  request_.reset();
  sent_ = false;
  // Keep ownership of any outstanding release, even if the root is already gone.
  if (pressed_ && *pressed_ != kInventory) pressed_.reset();
}

MenuEffect InventoryMenu::Refresh(std::uint64_t generation, const MenuIdentity& current,
                                  std::string_view server_status, Retry retry) {
  if (generation_ == 0 || generation != generation_ || !SameCharacter(shown_, current)) {
    generation_ = 0;
    shown_ = UnverifiedCharacter{};
  }
  auto next = std::holds_alternative<BoundCharacter>(shown_)
                  ? InventoryLinkStatus(server_status, retry)
                  : InventoryStatus::kUnavailable;
  if (generation_ != 0 && next == status_) return {};
  status_ = next;

  // A refusal can arrive on either side of the socket dropping. Keep the ticket or its error.
  const bool keep_reply = status_ == InventoryStatus::kRetryUnknown && (sent_ || !error_.empty());
  const bool queued = request_ && !sent_;
  if (generation_ != 0 && (HasLinkStatus(status_) || keep_reply) && !queued && focus_ != kNo) {
    return {};
  }

  MenuEffect effect;
  effect.clear_drafts = focus_ != kInventory;
  if (generation_ != 0 && effect.clear_drafts) effect.restore = original_;
  ResetDialog();
  return effect;
}

bool InventoryMenu::CanEdit() const {
  if (focus_ == kInventory || focus_ == kNo || request_) return false;
  return HasLinkStatus(status_) || std::holds_alternative<UnboundCharacter>(shown_);
}

InventoryView InventoryMenu::View() const {
  InventoryView view;
  ShowStatus(view, status_);
  view.error = error_;

  view.focus = focus_;
  view.dimmed = focus_ != kInventory;
  view.confirm_disconnect = focus_ == kNo;
  const bool editing = CanEdit();
  view.edit_credentials = editing;

  if (const auto* bound = std::get_if<BoundCharacter>(&shown_)) {
    view.character = "Bound";
    view.slot = bound->slot_name;
    view.seed = bound->seed;

    view.settings = HasLinkStatus(status_);
    view.connect = editing && server_present_ && status_ == InventoryStatus::kOffline;
    view.reconnect = editing && server_present_ && status_ == InventoryStatus::kOnline;
    view.disconnect =
        editing && (status_ == InventoryStatus::kOnline || status_ == InventoryStatus::kConnecting);
  } else if (generation_ != 0 && std::holds_alternative<UnboundCharacter>(shown_)) {
    view.character = "Unbound";
    view.settings = true;
    view.edit_slot = editing;
  } else {
    view.character = "Unverified";
  }

  return view;
}

void InventoryMenu::SetServerPresent(bool present) {
  if (CanEdit()) server_present_ = present;
}

bool InventoryMenu::Press(MenuTarget target, InventoryFocus original) {
  if (pressed_) return *pressed_ != kInventory;
  if (focus_ == kInventory) {
    if (target != kSettings || !View().settings) {
      pressed_ = kInventory;
      return false;
    }
    original_ = original;
  }
  const auto view = View();
  const bool disabled = (target == kDisconnect && !view.disconnect) ||
                        (target == kConnect && !view.connect) ||
                        (target == kReconnect && !view.reconnect);
  pressed_ = target == kInventory || disabled ? kDimmer : target;
  return true;
}

MenuEffect InventoryMenu::Release(MenuTarget target) {
  auto down = std::exchange(pressed_, std::nullopt);
  if (down == kInventory) return {};
  if (down == target) return Activate(target);
  return {.consumed = true};
}

MenuEffect InventoryMenu::Back() {
  if (focus_ == kInventory) return {};
  pressed_.reset();
  if (focus_ == kNo) {
    focus_ = kServer;
    return {.consumed = true};
  }
  ResetDialog();
  return {.consumed = true, .clear_drafts = true, .restore = original_};
}

MenuEffect InventoryMenu::Activate(MenuTarget target) {
  MenuEffect effect;
  effect.consumed = true;
  if (target == kBack || (focus_ == kNo && target == kNo)) return Back();
  if (request_) return effect;
  auto view = View();
  if (!view.dimmed) {
    if (target == kSettings && view.settings) focus_ = kServer;
    return effect;
  }

  if (view.confirm_disconnect) {
    if (target != kYes) return effect;
    focus_ = kServer;
    request_ = kDisconnect;
  } else if (target == kDisconnect && view.disconnect) {
    server_present_ = false;
    focus_ = kNo;
    effect.clear_drafts = true;
  } else if ((target == kConnect && view.connect) || (target == kReconnect && view.reconnect)) {
    request_ = target;
  } else if (((target == kServer || target == kPassword) && view.edit_credentials) ||
             (target == kSlot && view.edit_slot)) {
    focus_ = target;
  }
  if (request_) {
    error_ = {};
    effect.ticket = MenuTicket{.generation = generation_, .serial = ++serial_};
  }
  return effect;
}

MenuEffect InventoryMenu::Take(MenuTicket ticket) {
  if (!request_ || sent_ || ticket != MenuTicket{.generation = generation_, .serial = serial_}) {
    return {};
  }
  sent_ = true;
  server_present_ = false;
  return {.clear_drafts = true, .action = request_};
}

void InventoryMenu::Finish(MenuTicket ticket, MenuResult result) {
  if (!sent_ || ticket != MenuTicket{.generation = generation_, .serial = serial_}) return;
  request_.reset();
  sent_ = false;
  switch (result) {
    case MenuResult::kAccepted:
      return;
    case MenuResult::kPassword:
      error_ = "Check password";
      return;
    case MenuResult::kRejected:
      error_ = "Request rejected";
      return;
    case MenuResult::kUnreachable:
      error_ = "Server unreachable";
      return;
    case MenuResult::kWrongSeed:
      error_ = "Seed mismatch";
      return;
  }
}

}  // namespace cvap::ap
