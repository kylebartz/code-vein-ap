// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_CONNECTION_PANEL_H_
#define SRC_CV_INCLUDE_CV_CONNECTION_PANEL_H_

#include <atomic>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <string>

#include "base/error.h"
#include "cv/pointer_receiver.h"
#include "ue/containers.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

// Both builds retry removal of an inherited panel. Development builds also
// inspect the current preview while armed or shown.
void OnConnectionPanelTick(ue::GameThread game_thread);

// A recorded widget's slot: still holding it and usable, still holding it but held back by the
// load guard (being loaded or torn down), or holding something else or nothing.
enum class RecordedSlot : uint8_t { kLive, kBusy, kGone };
[[nodiscard]] RecordedSlot ProbeRecorded(ue::GameThread game_thread, int index, ue::Object object);

// The panel root we mounted, kept as plain host data so a later load can remove it if shutdown
// could not. No callback or pointer to mod code lives in the widget.
struct MountedPanel {
  ue::Object border;
  int index = -1;
  ue::Object tree;
  int tree_index = -1;

  [[nodiscard]] bool Pending() const { return border != ue::Object{}; }

  // A disabled control can still block clicks until its recorded root detaches.
  [[nodiscard]] Result<void> CheckRemoved() const {
    if (Pending()) return Fail("Settings panel removal pending");
    return {};
  }

  // Detaches the root once both slots are live, keeps the record while either is busy, and
  // forgets it once either slot holds another object. True when nothing is recorded any more.
  template <typename Probe, typename Detach>
  [[nodiscard]] bool Retire(Probe probe, Detach detach) {
    if (!Pending()) return true;
    const RecordedSlot own = probe(index, border);
    const RecordedSlot owner = probe(tree_index, tree);
    if (own == RecordedSlot::kGone || owner == RecordedSlot::kGone) {
      *this = {};
      return true;
    }
    if (own == RecordedSlot::kBusy || owner == RecordedSlot::kBusy) return false;
    detach(border, tree);
    *this = {};
    return true;
  }
};

}  // namespace cvap::cv

#ifdef CVAP_DEV
namespace cvap::cv {

// These are independent engine flags. Neither establishes where a mouse event went.
struct ControllerPointer {
  bool show_cursor = false;
  bool ignore_look = false;
};
[[nodiscard]] Result<ControllerPointer> ReadControllerPointer(ue::GameThread game_thread);

// An absent menu has no hover or event flags. "settled" also requires top-level ownership.
struct FieldPointer {
  bool settled = false;
  bool enabled = false;
  bool blocking = false;
  bool always_show = false;
  bool listener = false;
  bool hovered = false;
};
[[nodiscard]] Result<std::optional<FieldPointer>> ReadFieldPointer(ue::GameThread game_thread);

// The flag belongs to the menu, even when it rebuilds its tree. Recheck the slot
// and name before restoring it. Only the game thread may use these handles.
struct InventoryOwner {
  ue::Object menu;
  ue::FName name;
  int menu_index = -1;
  [[nodiscard]] bool Busy(ue::GameThread thread) const;
  [[nodiscard]] Result<void> ChangeCursor(ue::GameThread thread, bool enabled) const;
  bool operator==(const InventoryOwner&) const = default;
};

// Saved as plain host state. The caller supplies only the current eligible top menu
// (empty on close) and revalidates the menu before restoring a previous owner.
class InventoryCursorState {
 public:
  [[nodiscard]] bool Busy(ue::GameThread thread) const;
  [[nodiscard]] bool Changed() const { return changed_; }
  [[nodiscard]] Result<void> Update(ue::GameThread thread, InventoryOwner next);

  template <typename Read, typename Write>
  [[nodiscard]] Result<void> Update(InventoryOwner next, Read read, Write write) {
    if (next == held_) return {};
    if (changed_) {
      if (const auto restored = write(held_, false); !restored) return restored;
    }
    held_ = {};
    changed_ = false;
    if (!next.menu) return {};

    const auto original = read(next);
    if (!original) return std::unexpected(original.error());
    held_ = next;
    // Remember the obligation before the setter. A failed readback may follow a write.
    changed_ = !*original;
    if (changed_) return write(next, true);
    return {};
  }

 private:
  InventoryOwner held_;
  bool changed_ = false;
};

// The field menu's stock mouse dispatch, switched off only while the dimmed Settings view
// is open. Saved as plain host state, so a later load can finish a restore that shutdown
// could not. `write` sets the flag and reads it back. Restoring a replaced menu succeeds
// without touching it; a busy one fails and is retried. Reopening on the held menu reads
// the flag again, since a failed restore can leave it on.
class MenuMouseGate {
 public:
  [[nodiscard]] bool Closed() const { return closed_; }

  // A menu whose mouse events are already off is left alone and never turned on later.
  template <typename Read, typename Write>
  [[nodiscard]] Result<void> Close(InventoryOwner owner, Read read, Write write) {
    if (closed_) {
      if (owner != held_) return Fail("Settings mouse gate held by another menu");
      // A failed restore may have switched it back on. Write only if it did.
      const auto current = read(owner);
      if (!current) return std::unexpected(current.error());
      if (*current) return write(owner, false);
      return {};
    }
    const auto original = read(owner);
    if (!original) return std::unexpected(original.error());
    if (!*original) return {};
    // Remember the obligation before the setter. A failed readback may follow a write.
    held_ = owner;
    closed_ = true;
    return write(owner, false);
  }

  template <typename Write>
  [[nodiscard]] Result<void> Open(Write write) {
    if (!closed_) return {};
    if (const auto restored = write(held_, true); !restored) return restored;
    held_ = {};
    closed_ = false;
    return {};
  }

 private:
  InventoryOwner held_;
  bool closed_ = false;
};

// Restores a held obligation on the game thread, as shutdown and the retry do. Fails, and
// keeps the obligation, while the menu declarations are unresolved or the menu is busy.
[[nodiscard]] Result<void> RestoreMenuMouse(ue::GameThread game_thread, MenuMouseGate& gate);

struct StatsOwner {
  ue::Object tree;
  ue::Object selected;
  bool operator==(const StatsOwner&) const = default;
};

// Only RequestStop runs off the game thread. A queued inspection can outlive the field
// that requested it. After departure it may remove an old panel, never mount one.
class ConnectionPanelWatch {
 public:
  // Disabling, departure and reload also end the Settings control.
  void SetAutomatic(bool enabled);
  [[nodiscard]] bool Automatic() const { return automatic_; }
  // Only while automatic. The caller removes a card mounted in the other mode.
  void SetSettings(bool enabled, bool actions = false) {
    settings_ = automatic_ && enabled;
    actions_ = settings_ && actions;
  }
  [[nodiscard]] bool Settings() const { return settings_; }
  [[nodiscard]] bool Actions() const { return actions_; }
  // Hidden inspections only. One attempt per settled selection, then wait for
  // two absent samples before considering a new selection.
  [[nodiscard]] bool ShouldMount(StatsOwner owner, uint64_t tick);
  // False while waiting for a busy owner or when another listener has input.
  // A deferred restore blocks acquiring any replacement until the next inspection.
  [[nodiscard]] Result<bool> FollowInventory(ue::GameThread thread, InventoryCursorState& cursor,
                                             ue::Object menu);
  // If the original menu was busy on disable, retry cleanup even with no card or
  // active watcher. Both objects outlive their queued jobs.
  [[nodiscard]] Result<void> RetryCleanup(InventoryCursorState& cursor, uint64_t tick);
  [[nodiscard]] bool PreviewTick(bool shown, bool in_field, uint64_t tick);
  [[nodiscard]] bool Tick(bool in_field, uint64_t tick);
  enum class Work : uint8_t { kInspect, kRemove, kSkip };
  [[nodiscard]] Work Begin();
  void RequestStop() { stopping_.store(true); }
  [[nodiscard]] bool Stopping() const { return stopping_.load(); }
  void Stop();

 private:
  std::atomic<bool> stopping_ = false;
  StatsOwner candidate_;
  bool automatic_ = false;
  bool settings_ = false;
  bool actions_ = false;
  bool first_inventory_check_ = false;
  bool suppressed_ = false;
  bool absent_ = false;
  bool cancelled_ = false;
  bool pending_ = false;
  bool leaving_ = false;
  bool stopped_ = false;
  bool cleanup_queued_ = false;
  uint64_t next_cleanup_ = 0;
  bool in_field_ = false;
  uint64_t next_ = 0;
};

// Development only. The private native CheckBox is not focusable, so only its own
// left-button down and up inside its bounds, with mouse capture, can toggle it
// (research/connection-ui.md, "Native checkbox as a possible Settings control").
// The sampled checked level opens and closes a read-only view. It never
// authorizes a client request. Samples come from the panel's periodic inspection.
struct SettingsSample {
  bool pressed = false;
  bool captured = false;
  bool hovered = false;
  bool checked = false;
  bool focused = false;
  bool dimmer_hovered = false;
};

class SettingsWatch {
 public:
  enum class Change : uint8_t { kNone, kToggleHover, kDimmerHover, kShow, kHide, kRetire };
  // A held press defers the view until release, so a drag off the control or a
  // double click between samples changes nothing. A click counts only after a
  // control hover reported since the last open, close or dimmer crossing. Focus
  // or an inconsistent native state retires the whole panel.
  [[nodiscard]] Change Observe(SettingsSample sample);
  [[nodiscard]] bool Visible() const { return visible_; }

 private:
  bool visible_ = false;
  bool toggle_seen_ = false;
  bool dimmer_seen_ = false;
};

[[nodiscard]] bool SettingsFit(float card_width, float card_height, float control_width,
                               float control_height, float dialog_width, float dialog_height);

enum class PanelTint : uint8_t { kNeutral, kGreen, kYellow, kRed };

// Only private DownAndUp controls under the current Settings owner may send
// button events. Show, Hide and Refresh carry just the owner, with no button
// or batch. Refresh checks a pending request or offer on idle inspections.
enum class SettingsAction : uint8_t { kConnect, kReconnect, kDisconnect, kYes, kNo };
enum class ActionEvent : uint8_t { kShow, kHide, kPressed, kReleased, kClicked, kRefresh };

struct ActionInput {
  PointerOwner owner;
  ActionEvent event = ActionEvent::kHide;
  SettingsAction target = SettingsAction::kConnect;
  uint64_t control = 0;
  uint64_t batch = 0;
};

struct ButtonBatch;
struct ButtonEvent;

// The message is a fixed status or result. Never include drafts or credentials.
struct ActionView {
  bool connect = false;
  bool reconnect = false;
  bool disconnect = false;
  bool confirm_disconnect = false;
  std::u16string message;

  // Waiting shows No alone. Confirmation needs a complete, untruncated
  // description of the proposed binding. Never include server credentials.
  bool confirm_bind = false;
  bool cancel_bind = false;
  std::u16string offer;

  [[nodiscard]] bool NeedsRefresh() const { return cancel_bind || confirm_bind; }
  [[nodiscard]] bool Valid() const;

  // Check the unwrapped desired size before revealing Yes and on its events.
  [[nodiscard]] bool OfferFits(float width, float height) const;

  // Only one of Connect and Reconnect can occupy the primary button's position.
  [[nodiscard]] bool Shows(SettingsAction target) const;
  // Each delivery can replace this view. Stop before an old gesture reaches new choices.
  [[nodiscard]] Result<void> Dispatch(
      const ButtonBatch& batch,
      const std::function<Result<void>(SettingsAction, ButtonEvent)>& send) const;
  bool operator==(const ActionView&) const = default;
};

// "current" rechecks the full identity before publishing a widget and when
// toggling Settings. Idle inspections use "held" to check character lifetime
// without touching the carrier or server. The optional action callback must
// recheck identity on each input and release its session on Hide.
struct PanelCaption {
  std::u16string text;
  PanelTint tint = PanelTint::kNeutral;
  std::function<bool(ue::GameThread)> current;
  std::function<bool(ue::GameThread)> held;
  std::function<Result<ActionView>(ue::GameThread, const ActionInput&)> actions = nullptr;
};
using ReadPanelText = PanelCaption (*)(ue::GameThread);

[[nodiscard]] bool PreviewFits(float width, float height, float scale, float text_width,
                               float text_height);
// Installed before starting the game thread. Previews require explicit opt-in.
void SetPreviewReader(ReadPanelText read);
[[nodiscard]] Result<void> PreviewConnectionPanel(ue::GameThread game_thread);
// Enable only in a quiet Offline field with no explicit preview. Field departure or reload
// clears the opt-in. The stock inventory keeps its cursor while it owns input. Disabling
// requests cursor restoration and card removal without closing the stock menu.
// Cleanup can wait for a busy menu or widget to become available.
[[nodiscard]] Result<void> SetAutomaticStats(ue::GameThread game_thread, bool enabled);
// Explicit development opt-in, only while automatic Stats is on and no card is shown:
// the next settled Stats adds the read-only Settings control and its dimmed view.
// Disabling disarms the control immediately. A busy root can still block clicks.
// Both disable and ReadSettingsPointer report "Settings panel removal pending"
// until cleanup completes. The opt-in ends with automatic Stats.
[[nodiscard]] Result<void> SetSettingsControl(ue::GameThread game_thread, bool enabled);
// A separate opt-in for private action buttons, with the same lifetime as
// SetSettingsControl. Disabling either also removes the other.
[[nodiscard]] Result<void> SetSettingsActions(ue::GameThread game_thread, bool enabled);

// Measured viewport pixels from the widget's last arranged geometry.
struct PixelRect {
  float left = 0;
  float top = 0;
  float right = 0;
  float bottom = 0;
};
// Read-only. No caption text, values or addresses. An empty result confirms
// absence. A recorded root awaiting removal returns an error instead.
struct SettingsPointer {
  SettingsSample sample;
  bool view = false;
  PixelRect control;
  PixelRect dialog;
};
[[nodiscard]] Result<std::optional<SettingsPointer>> ReadSettingsPointer(
    ue::GameThread game_thread);
// From shutdown before the game thread stops. Removes only the panel we mounted.
void RemoveConnectionPanel();

}  // namespace cvap::cv
#endif

#endif  // SRC_CV_INCLUDE_CV_CONNECTION_PANEL_H_
