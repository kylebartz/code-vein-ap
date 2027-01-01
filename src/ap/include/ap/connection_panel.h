// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_CONNECTION_PANEL_H_
#define SRC_AP_INCLUDE_AP_CONNECTION_PANEL_H_

#include <cstdint>
#include <functional>
#include <string>

#include "ap/connection_menu.h"
#include "ap/inventory_menu.h"
#include "base/error.h"
#include "cv/connection_panel.h"
#include "cv/pointer_receiver.h"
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

// The pointer effects of one up, kept even when its request fails. The error is the
// request API's, for the entry boundary to log. The dialog shows only the policy's
// fixed message.
struct SettingsReply {
  cv::PointerReply pointer;
  Result<void> request;
};

// A Settings control's receiver identifier: the policy target plus one, so zero stays
// stock (or the blocking background while modal), as cv::PointerHit requires.
[[nodiscard]] constexpr std::uint64_t SettingsControl(MenuTarget target) {
  return static_cast<std::uint64_t>(target) + 1;
}

// One dialog driven by matched native pointer edges. The receiver pairs each down with its
// release before the policy sees it. Only a matched primary release on the pressed
// control activates it, and the dialog revalidates owner, binding and status at
// that release before handing a request to the library. Retry evidence comes
// from the caller. The library exposes none, so without other evidence pass
// kUnknown. Nothing here logs or shows the endpoint or password, and the adapter
// wipes its own copies after the handoff.
// Not wired to native input yet (research/connection-ui.md, "Settings adapter
// on matched edges").
class SettingsSession {
 public:
  // Fills the edits for one request, only on a matched Connect or Reconnect release.
  // Empty reads the configured endpoint. An editor reader takes and clears its drafts.
  using ReadEdits = std::function<Result<void>(ue::GameThread, MenuEdits&)>;
  // `present` says whether a server draft exists. Without a verified native read the
  // editors can't tell, so pass false: Connect and Reconnect then stay disabled.
  SettingsSession(ue::GameThread thread, cv::PointerOwner owner, ReadEdits read = {},
                  bool present = false);

  // Apply the reply's consume and capture before the next edge, as cv::PointerReceiver asks.
  [[nodiscard]] cv::PointerReply Down(ue::GameThread thread, cv::PointerButton button,
                                      cv::PointerHit hit, Retry retry);
  [[nodiscard]] SettingsReply Up(ue::GameThread thread, cv::PointerButton button,
                                 cv::PointerHit hit, bool captured, Retry retry);
  // Native capture loss before the last up retires the session. Keep routing held ups.
  // After retirement the caller hides the dialog and clears its editors.
  void CaptureLost(ue::GameThread thread);
  void Stop(ue::GameThread thread);
  [[nodiscard]] bool Retired() const { return mouse_.Retired(); }
  // Retired with no held button: the native receiver may go.
  [[nodiscard]] bool CanDetach() const { return mouse_.CanDetach(); }
  [[nodiscard]] InventoryView View() const { return dialog_.View(); }

 private:
  void Refresh(ue::GameThread thread, Retry retry);
  void Retire(ue::GameThread thread);

  cv::PointerOwner owner_;
  [[nodiscard]] bool Present() const;
  [[nodiscard]] Result<void> Read(ue::GameThread thread, MenuTarget target, MenuEdits& edits);

  ReadEdits read_;
  bool present_;
  cv::PointerReceiver mouse_;
  InventoryDialog dialog_;
  bool retired_ = false;
};

// One status snapshot and the full verified pair. Empty for other characters.
[[nodiscard]] cv::PanelCaption ReadStatsPreview(ue::GameThread game_thread);

// Text for a fresh field panel. Read once on opening in a queued game-thread job.
[[nodiscard]] cv::PanelCaption ReadConnectionPanelText(ue::GameThread game_thread);

}  // namespace cvap::ap
#endif

#endif  // SRC_AP_INCLUDE_AP_CONNECTION_PANEL_H_
