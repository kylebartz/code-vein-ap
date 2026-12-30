// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_INVENTORY_MENU_H_
#define SRC_AP_INCLUDE_AP_INVENTORY_MENU_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "ap/connection_menu.h"

namespace cvap::ap {

enum class Retry : std::uint8_t { kUnknown, kStopped, kRetrying };
enum class InventoryStatus : std::uint8_t {
  kUnavailable,
  kRetryUnknown,
  kOnline,
  kConnecting,
  kOffline
};
// Shared by the passive preview and interactive menu. A dropped socket alone
// does not tell us whether the client will retry.
[[nodiscard]] InventoryStatus InventoryLinkStatus(std::string_view link, Retry retry);

enum class MenuTarget : std::uint8_t {
  kInventory,
  kSettings,
  kServer,
  kPassword,
  kSlot,
  kConnect,
  kReconnect,
  kDisconnect,
  kYes,
  kNo,
  kBack,
  kDimmer
};
enum class MenuResult : std::uint8_t { kAccepted, kRejected, kPassword, kUnreachable, kWrongSeed };

struct InventoryFocus {
  std::uint64_t selection;
  std::uint64_t focus;
};

struct InventoryView {
  std::string_view status;
  std::string_view color;
  std::string_view character;
  std::string slot;
  std::string seed;
  std::string_view error;
  bool settings = false;
  bool dimmed = false;
  bool confirm_disconnect = false;
  MenuTarget focus = MenuTarget::kInventory;
  bool edit_credentials = false;
  bool edit_slot = false;
  bool mask_password = true;
  bool connect = false;
  bool reconnect = false;
  bool disconnect = false;
};

struct MenuTicket {
  std::uint64_t generation;
  std::uint64_t serial;
  bool operator==(const MenuTicket&) const = default;
};

// Apply effects before the next event. Clear drafts immediately after any synchronous
// handoff, including on failure. Restore only after revalidating both focus targets.
struct MenuEffect {
  bool consumed = false;
  bool clear_drafts = false;
  std::optional<InventoryFocus> restore = std::nullopt;
  std::optional<MenuTicket> ticket = std::nullopt;
  std::optional<MenuTarget> action = std::nullopt;
};

// Accept only a verified endpoint supplied separately from credentials and identity.
[[nodiscard]] std::string_view InventoryPrefill(std::string_view verified_endpoint);

// One instance per unique nonzero root and attachment generation. Refresh before input,
// dispatch and replies. The adapter owns all text edits, including the masked password.
class InventoryMenu {
 public:
  InventoryMenu(std::uint64_t generation, MenuIdentity shown);
  InventoryMenu(const InventoryMenu&) = delete;
  InventoryMenu& operator=(const InventoryMenu&) = delete;
  ~InventoryMenu() = default;
  InventoryMenu(InventoryMenu&&) = delete;
  InventoryMenu& operator=(InventoryMenu&&) = delete;

  // A lost or changed generation or identity (even transiently Unverified) retires this
  // instance permanently. Use a fresh generation to reopen. Unavailable server status
  // alone can recover. During a gap in retry evidence keep the outstanding ticket
  // or its matching error. Supply MenuServerStatus and independent retry evidence.
  [[nodiscard]] MenuEffect Refresh(std::uint64_t generation, const MenuIdentity& current,
                                   std::string_view server_status, Retry retry);
  [[nodiscard]] InventoryView View() const;
  void SetServerPresent(bool present);

  // Serialize all calls on one thread. Press returns true to consume the down event.
  // Deliver exactly one Release to this instance before the next Press, even for a
  // stock drag, after Back or after retirement. Suppress stock up if consumed is true.
  [[nodiscard]] bool Press(MenuTarget target, InventoryFocus original);
  [[nodiscard]] MenuEffect Release(MenuTarget target);
  [[nodiscard]] MenuEffect Back();
  // Once only. Hand the original snapshot and current edits to the existing request API
  // synchronously and clear the editors immediately, including on failure.
  [[nodiscard]] MenuEffect Take(MenuTicket ticket);
  void Finish(MenuTicket ticket, MenuResult result);

 private:
  [[nodiscard]] bool CanEdit() const;
  void ResetDialog();
  [[nodiscard]] MenuEffect Activate(MenuTarget target);

  std::uint64_t generation_;
  MenuIdentity shown_;
  InventoryStatus status_ = InventoryStatus::kUnavailable;
  MenuTarget focus_ = MenuTarget::kInventory;
  std::optional<MenuTarget> pressed_;
  InventoryFocus original_{};
  bool server_present_ = false;
  std::uint64_t serial_ = 0;
  std::optional<MenuTarget> request_;
  bool sent_ = false;
  std::string_view error_;
};

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_INVENTORY_MENU_H_
