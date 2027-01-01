// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_CONNECTION_PANEL_H_
#define SRC_AP_INCLUDE_AP_CONNECTION_PANEL_H_

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "ap/connection_menu.h"
#include "ap/inventory_menu.h"
#include "base/error.h"
#include "cv/connection_panel.h"
#include "cv/pointer_receiver.h"
#include "cv/settings_editor.h"
#include "ue/game_thread.h"

#ifdef CVAP_DEV
namespace cvap::ap {

struct MenuEdits {
  std::string server;
  std::string password;
};

// One game-thread dialog per unique nonzero menu owner. The native caller keeps
// edits in its controls and clears them whenever the returned effect asks.
class InventoryDialog {
 public:
  InventoryDialog(ue::GameThread thread, std::uint64_t owner);

  InventoryMenu& Input() { return menu_; }
  [[nodiscard]] InventoryView View() const { return menu_.View(); }
  [[nodiscard]] MenuEffect Refresh(ue::GameThread thread, std::uint64_t owner, Retry retry);

  // Refresh before input. Submit once on release, passing independent retry evidence.
  // Clear editors on error too. A returned action only means local handoff.
  [[nodiscard]] Result<MenuEffect> Submit(ue::GameThread thread, std::uint64_t owner,
                                          MenuTicket ticket, MenuEdits edits,
                                          Retry retry = Retry::kUnknown);

 private:
  std::uint64_t attachment_;
  MenuIdentity shown_;
  InventoryMenu menu_;
};

// The effects of one edge, kept even when its request or its editors fail. Both errors are
// fixed strings for the entry boundary to log: `request` the request API's, `drafts` the
// editors'. The dialog shows only the policy's fixed message.
struct SettingsReply {
  cv::PointerReply pointer;
  Result<void> request;
  Result<void> drafts;
  bool queued = false;
};

// A Settings control's receiver identifier: the policy target plus one, so zero stays
// stock (or the blocking background while modal), as cv::PointerHit requires.
[[nodiscard]] constexpr std::uint64_t SettingsControl(MenuTarget target) {
  return static_cast<std::uint64_t>(target) + 1;
}

// One mounted private UButton. Use IDs unique within a fresh owner on each mount,
// and recheck its owner, enabled state and the inventory mouse gate on each event.
struct SettingsButton {
  cv::PointerOwner owner;
  MenuTarget target;
  std::uint64_t control;
  bool enabled;
  bool gate_closed;
  bool operator==(const SettingsButton&) const = default;
};

enum class ButtonEvent : std::uint8_t { kPressed, kReleased, kClicked };

// One native DownAndUp gesture. Both the bound controls and the binding
// prompt reset it whenever the view changes meaning.
class SettingsClick {
 public:
  [[nodiscard]] bool Observe(SettingsButton button, ButtonEvent event, std::uint64_t batch,
                             std::string_view status);
  void Reset() { press_.reset(); }

 private:
  struct Press {
    SettingsButton button;
    std::string_view status;
    std::uint64_t released = 0;
  };
  std::optional<Press> press_;
};

// One dialog driven by matched native pointer edges. The receiver pairs each down with its
// release before the policy sees it. Only a matched primary release on the pressed
// control activates it, and the dialog revalidates owner, binding and status at
// that release before handing a request to the library. Retry evidence comes
// from the caller. Only a completed stop permits Connect during disconnection.
// The session drives the private editors as the policy's effects ask: it makes them when
// the credentials become editable, allows editing only while they are, clears them on
// every clear_drafts and on retirement, and takes their drafts only on a matched Connect
// or Reconnect release. Without a factory, or with two empty drafts from a made editor, that
// request uses the configured endpoint. After any failed make or an editor failure it ends in
// the fixed rejection instead, until a later opening makes editors. Nothing here logs or shows the
// endpoint or password, and the adapter wipes its own copies after the handoff. Native input uses
// only the configured endpoint in the development opt-in (research/connection-ui.md, "Settings
// adapter on matched edges").
class SettingsSession {
 public:
  // Makes and mounts fresh editors for one opening of the credentials, mounting them only
  // from a successful cv::SettingsEditor::Create. Called at most once per opening. Leave it
  // empty for a dialog that only ever uses the configured endpoint: a factory that fails,
  // for any reason (reading unsupported included), refuses it.
  using MakeEditor = std::function<Result<cv::SettingsEditor>(ue::GameThread)>;
  SettingsSession(ue::GameThread thread, cv::PointerOwner owner, MakeEditor make = {});

  // Open the configured-only dialog after the stock Settings toggle's activation.
  [[nodiscard]] Result<void> OpenConfigured(ue::GameThread thread, Retry retry);

  // Apply the reply's consume and capture before the next edge, as cv::PointerReceiver asks.
  [[nodiscard]] SettingsReply Down(ue::GameThread thread, cv::PointerButton button,
                                   cv::PointerHit hit, Retry retry);
  [[nodiscard]] SettingsReply Up(ue::GameThread thread, cv::PointerButton button,
                                 cv::PointerHit hit, bool captured, Retry retry);
  // Alternative to Down/Up for private DownAndUp buttons. Deliver notifications in
  // order on the game thread. A nonzero batch identifies one drain of the event queue.
  // Released and Clicked must arrive together. Slate owns the pointer and capture.
  // Never feed the same gesture through both paths.
  [[nodiscard]] SettingsReply Button(ue::GameThread thread, SettingsButton button,
                                     ButtonEvent event, std::uint64_t batch, Retry retry);
  // Cancel a pending button gesture on capture loss or deactivation. Losing raw
  // receiver capture before its last up also retires the session. Hide the dialog
  // after retirement and keep routing held ups.
  [[nodiscard]] Result<void> CaptureLost(ue::GameThread thread);
  // Call again while CanDetach is false and no edge is left to deliver.
  [[nodiscard]] Result<void> Stop(ue::GameThread thread);
  [[nodiscard]] bool Retired() const { return mouse_.Retired(); }
  // Retired with no held button and the editors out of their panels: the native
  // receiver and the dialog may go.
  [[nodiscard]] bool CanDetach() const { return mouse_.CanDetach() && !editor_; }
  [[nodiscard]] InventoryView View() const { return dialog_.View(); }

 private:
  [[nodiscard]] MenuEffect Refresh(ue::GameThread thread, Retry retry);
  [[nodiscard]] bool Release(ue::GameThread thread, MenuTarget target, Retry retry,
                             SettingsReply& reply);
  void Retire(ue::GameThread thread);
  [[nodiscard]] bool Present() const;
  [[nodiscard]] Result<void> Read(ue::GameThread thread, MenuTarget target, MenuEdits& edits);
  [[nodiscard]] Result<void> Drop(ue::GameThread thread);
  [[nodiscard]] Result<void> Drafts(ue::GameThread thread, bool clear);

  SettingsClick click_;
  cv::PointerOwner owner_;
  MakeEditor make_;
  std::optional<cv::SettingsEditor> editor_;
  // Set once the current opening made (or failed to make) its editors.
  bool made_ = false;
  // Set when making editors failed or an editor failed on its own: their drafts are gone, so
  // no request may use the configured endpoint in their place until an opening makes editors.
  bool lost_ = false;
  bool configured_;
  cv::PointerReceiver mouse_;
  InventoryDialog dialog_;
  bool retired_ = false;
};

// A status snapshot and the full verified pair, or Unbound for a configured
// character awaiting consent. Actions require the explicit development opt-in.
[[nodiscard]] cv::PanelCaption ReadStatsPreview(ue::GameThread game_thread);

// Text for a fresh field panel. Read once on opening in a queued game-thread job.
[[nodiscard]] cv::PanelCaption ReadConnectionPanelText(ue::GameThread game_thread);

}  // namespace cvap::ap
#endif

#endif  // SRC_AP_INCLUDE_AP_CONNECTION_PANEL_H_
