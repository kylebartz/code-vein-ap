// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/connection_panel.h"

#include <algorithm>
#include <cstdint>
#include <expected>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "gml/archipelago/client.h"
#include "gml/archipelago/session.h"

#include "ap/bind_prompt.h"
#include "ap/config.h"
#include "ap/connection_menu.h"
#include "ap/inventory_menu.h"
#include "ap/menu_actions.h"
#include "ap/new_game.h"
#include "ap/runtime.h"
#include "ap/save_binding.h"
#include "base/error.h"
#include "cv/connection_panel.h"
#include "cv/flow.h"
#include "cv/pointer_receiver.h"
#include "cv/settings_editor.h"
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

Retry ConnectionRetry() {
  auto& state = runtime::State();
  const std::scoped_lock lock(state.mutex);
  return state.client && state.client->IsDisconnected() ? Retry::kStopped : Retry::kUnknown;
}

Badge PreviewBadge(ue::GameThread thread, const BoundCharacter& bound) {
  using enum cv::PanelTint;
  const auto link = MenuServerStatus(thread, bound);
  switch (InventoryLinkStatus(link, ConnectionRetry())) {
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

  if (preview) {
    const auto owner = CurrentBindOwner(game_thread);
    if (!owner) return {};
    return {.text = u"Archipelago\nUnbound",
            .current = [shown = *owner](
                           ue::GameThread thread) { return CurrentBindOwner(thread) == shown; },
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
Result<void> ReadConfigured(MenuEdits& edits) {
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

SettingsSession::SettingsSession(ue::GameThread thread, cv::PointerOwner owner, MakeEditor make)
    : owner_(owner),
      make_(std::move(make)),
      configured_(ConfiguredPresent()),
      mouse_(owner),
      dialog_(thread, owner.generation) {
  if (mouse_.Retired()) Retire(thread);
}

// Live editors stand for a server draft: their text is read only at the handoff, and an
// empty draft falls back to the configured endpoint.
bool SettingsSession::Present() const {
  return configured_ || (editor_ && !editor_->Retired() && editor_->Available());
}

// Only Connect and Reconnect carry drafts. A Disconnect never reads them; the policy's
// clear_drafts clears them. The configured endpoint stands in only without a factory, or
// when this opening's editor handed over two empty drafts.
Result<void> SettingsSession::Read(ue::GameThread thread, MenuTarget target, MenuEdits& edits) {
  if (target != MenuTarget::kConnect && target != MenuTarget::kReconnect) return {};
  // A retired editor fails its Take, so its drafts never turn into the configured ones.
  if (lost_) return Fail("Settings drafts lost");
  if (editor_) {
    cv::SettingsDrafts drafts;
    if (auto taken = editor_->Take(thread, drafts); !taken) {
      lost_ = true;
      return taken;
    }
    if (!drafts.Server().empty() || !drafts.Password().empty()) {
      edits = {.server = ue::ToUtf8(drafts.Server()), .password = ue::ToUtf8(drafts.Password())};
      return {};
    }
  }
  auto read = ReadConfigured(edits);
  if (!read) Wipe(edits);
  return read;
}

// Detaches a retired editor's boxes and drops it once both are out. A busy box keeps it.
Result<void> SettingsSession::Drop(ue::GameThread thread) {
  if (!editor_) return {};
  Result<void> result;
  if (!editor_->Cleared()) result = editor_->Clear(thread);
  if (editor_->Cleared()) editor_.reset();
  return result;
}

// Applies the policy's draft effects after an edge: clears the editors when it asks or the
// session retired, then makes them once per opening of the credentials and allows editing
// only while the view does. An editor whose clear failed stays until a later clear succeeds.
// A failed make, or one that fails on its own, marks the drafts lost until a later opening
// makes editors.
Result<void> SettingsSession::Drafts(ue::GameThread thread, bool clear) {
  Result<void> result;
  if (clear || retired_) made_ = false;
  if (editor_ && (clear || retired_ || editor_->Retired())) result = Drop(thread);

  const bool editable = !retired_ && View().edit_credentials;
  if (editable && !editor_ && !made_ && make_) {
    made_ = true;
    auto made = make_(thread);
    // Any failed make, whatever its cause, loses this opening's drafts: only an absent
    // factory means the configured endpoint on purpose.
    if (!made) {
      lost_ = true;
      return std::unexpected(made.error());
    }
    editor_.emplace(std::move(*made));
    lost_ = false;
  }
  if (editor_ && !editor_->Retired()) {
    // Lost reading is not editable, not a failure: the editor stays read-only and live.
    const bool open = editable && editor_->Available();
    if (auto allowed = editor_->Allow(thread, open); !allowed) {
      // Allow's failure retired the editor and started its clear. Its error is the one
      // reported; a busy box shows again on the next edge's retry.
      lost_ = true;
      if (result) result = allowed;
      [[maybe_unused]] const auto dropped = Drop(thread);
    }
  }
  return result;
}

// Discrete pointer edges only: the carrier is never read per frame.
MenuEffect SettingsSession::Refresh(ue::GameThread thread, Retry retry) {
  if (mouse_.Retired()) {
    Retire(thread);
    return {};
  }
  return dialog_.Refresh(thread, owner_.generation, retry);
}

// Generation zero retires the policy for good. Held releases still reach it.
void SettingsSession::Retire(ue::GameThread thread) {
  if (std::exchange(retired_, true)) return;
  click_.Reset();
  static_cast<void>(dialog_.Refresh(thread, 0, Retry::kUnknown));
}

SettingsReply SettingsSession::Down(ue::GameThread thread, cv::PointerButton button,
                                    cv::PointerHit hit, Retry retry) {
  if (button == cv::PointerButton::kPrimary) click_.Reset();
  SettingsReply reply{.pointer = mouse_.Down(button, hit), .request = {}, .drafts = {}};
  // The receiver retires on another owner even for a stock edge.
  if (mouse_.Retired()) Retire(thread);
  auto& menu = dialog_.Input();
  const InventoryFocus original{.selection = owner_.selection, .focus = owner_.focus};
  bool clear = false;
  // A stock press still owes the policy its release, so a drag into a control stays stock.
  if (!reply.pointer.consumed) {
    static_cast<void>(menu.Press(MenuTarget::kInventory, original));
  } else if (reply.pointer.action == cv::PointerAction::kPress) {
    clear = Refresh(thread, retry).clear_drafts;
    static_cast<void>(menu.Press(Target(hit), original));
  }
  reply.drafts = Drafts(thread, clear);
  return reply;
}

SettingsReply SettingsSession::Up(ue::GameThread thread, cv::PointerButton button,
                                  cv::PointerHit hit, bool captured, Retry retry) {
  SettingsReply reply{.pointer = mouse_.Up(button, hit, captured), .request = {}, .drafts = {}};
  if (mouse_.Retired()) Retire(thread);
  auto& menu = dialog_.Input();
  bool clear = false;
  if (!reply.pointer.consumed) {
    static_cast<void>(menu.Release(MenuTarget::kInventory));
  } else if (reply.pointer.action == cv::PointerAction::kCancel) {
    // Off target, after capture loss or a mixed gesture: the press ends with no activation.
    clear = menu.Release(MenuTarget::kDimmer).clear_drafts;
  } else if (reply.pointer.action == cv::PointerAction::kRelease) {
    clear = Refresh(thread, retry).clear_drafts;
    clear = Release(thread, Target(hit), retry, reply) || clear;
  }
  reply.drafts = Drafts(thread, clear);
  menu.SetServerPresent(Present());
  return reply;
}

// Returns the policy's clear request. Even after a failed read, submit the ticket
// with empty edits for the fixed rejection. Pointer effects stand on failure.
bool SettingsSession::Release(ue::GameThread thread, MenuTarget target, Retry retry,
                              SettingsReply& reply) {
  const auto effect = dialog_.Input().Release(target);
  if (!effect.ticket) return effect.clear_drafts;
  MenuEdits edits;
  const auto read = Read(thread, target, edits);
  const auto submitted =
      dialog_.Submit(thread, owner_.generation, *effect.ticket, std::move(edits), retry);
  if (!read) {
    reply.request = read;
  } else if (!submitted) {
    reply.request = std::unexpected(submitted.error());
  }
  reply.queued = submitted && submitted->action.has_value();
  return effect.clear_drafts || !submitted || submitted->clear_drafts;
}

namespace {

bool Enabled(const InventoryView& view, MenuTarget target) {
  using enum MenuTarget;
  switch (target) {
    case kConnect:
      return view.connect;
    case kReconnect:
      return view.reconnect;
    case kDisconnect:
      return view.disconnect;
    case kYes:
    case kNo:
      return view.confirm_disconnect;
    default:
      return false;
  }
}

}  // namespace

// Steam's DownAndUp path broadcasts Released before Clicked in a single up.
// Capture loss or a drag off the button can give Released alone (connection-ui.md,
// "Native source for the adapter"). Only a new press can start another gesture.
bool SettingsClick::Observe(SettingsButton button, ButtonEvent event, std::uint64_t batch,
                            std::string_view status) {
  auto previous = std::exchange(press_, std::nullopt);
  if (batch == 0 || button.control == 0 || !button.enabled || !button.gate_closed) {
    return false;
  }
  if (event == ButtonEvent::kPressed) {
    press_ = Press{.button = button, .status = status};
    return false;
  }
  if (!previous || previous->button != button || previous->status != status) return false;
  if (event == ButtonEvent::kReleased && previous->released == 0) {
    previous->released = batch;
    press_ = previous;
  }
  return event == ButtonEvent::kClicked && previous->released == batch;
}

SettingsReply SettingsSession::Button(ue::GameThread thread, SettingsButton button,
                                      ButtonEvent event, std::uint64_t batch, Retry retry) {
  SettingsReply reply{};
  if (button.owner != owner_) return {.pointer = {}, .request = {}, .drafts = Stop(thread)};
  bool clear = Refresh(thread, retry).clear_drafts;
  const auto view = View();
  if (!Enabled(view, button.target)) button.enabled = false;
  if (click_.Observe(button, event, batch, view.status)) {
    auto& menu = dialog_.Input();
    static_cast<void>(
        menu.Press(button.target, {.selection = owner_.selection, .focus = owner_.focus}));
    clear = Release(thread, button.target, retry, reply) || clear;
  }
  reply.drafts = Drafts(thread, clear);
  dialog_.Input().SetServerPresent(Present());
  return reply;
}

Result<void> SettingsSession::CaptureLost(ue::GameThread thread) {
  click_.Reset();
  mouse_.CaptureLost();
  if (mouse_.Retired()) Retire(thread);
  return Drafts(thread, false);
}

Result<void> SettingsSession::Stop(ue::GameThread thread) {
  mouse_.Stop();
  Retire(thread);
  return Drafts(thread, false);
}

Result<void> SettingsSession::OpenConfigured(ue::GameThread thread, Retry retry) {
  static_cast<void>(Refresh(thread, retry));
  auto& menu = dialog_.Input();
  if (make_ || !View().settings || View().dimmed) return Fail("Settings unavailable");
  static_cast<void>(
      menu.Press(MenuTarget::kSettings, {.selection = owner_.selection, .focus = owner_.focus}));
  static_cast<void>(menu.Release(MenuTarget::kSettings));
  menu.SetServerPresent(Present());
  if (!View().dimmed) return Fail("Settings did not open");
  return {};
}

namespace {

MenuTarget Target(cv::SettingsAction action) {
  using enum cv::SettingsAction;
  switch (action) {
    case kConnect:
      return MenuTarget::kConnect;
    case kReconnect:
      return MenuTarget::kReconnect;
    case kDisconnect:
      return MenuTarget::kDisconnect;
    case kYes:
      return MenuTarget::kYes;
    case kNo:
      return MenuTarget::kNo;
  }
  return MenuTarget::kDimmer;
}

cv::ActionView Actions(const InventoryView& view) {
  return {.connect = view.connect,
          .reconnect = view.reconnect,
          .disconnect = view.disconnect,
          .confirm_disconnect = view.confirm_disconnect,
          .message = view.confirm_disconnect
                         ? u"Disconnect from Archipelago?"
                         : ue::ToUtf16(view.error.empty() ? view.status : view.error),
          .offer = {}};
}

SettingsButton Control(const cv::ActionInput& input) {
  // The panel verifies button ownership and the closed mouse gate before delivery.
  return {.owner = input.owner,
          .target = Target(input.target),
          .control = input.control,
          .enabled = true,
          .gate_closed = true};
}

ButtonEvent EdgeOf(cv::ActionEvent event) {
  if (event == cv::ActionEvent::kPressed) return ButtonEvent::kPressed;
  if (event == cv::ActionEvent::kReleased) return ButtonEvent::kReleased;
  return ButtonEvent::kClicked;
}

// Copies of a caption refer to one mount. Once a request queues, a fresh
// opening is needed to present the asynchronous result and enable new actions.
class ConfiguredActions {
 public:
  [[nodiscard]] Result<cv::ActionView> Apply(ue::GameThread thread, const cv::ActionInput& input) {
    using enum cv::ActionEvent;
    if (input.event == kShow) {
      if (session_) return Fail("Settings already open");
      owner_ = input.owner;
      session_.emplace(thread, owner_);
      const auto opened = session_->OpenConfigured(thread, ConnectionRetry());
      if (!opened) {
        session_.reset();
        return std::unexpected(opened.error());
      }
      queued_ = false;
      return Actions(session_->View());
    }
    if (!session_ || input.owner != owner_) return Fail("Settings owner changed");
    if (input.event == kHide) {
      const auto stopped = session_->Stop(thread);
      if (!stopped) return std::unexpected(stopped.error());
      session_.reset();
      return cv::ActionView{};
    }
    if (input.event == kRefresh) return Fail("unexpected Settings refresh");
    return Edge(thread, input, *session_);
  }

 private:
  Result<cv::ActionView> Edge(ue::GameThread thread, const cv::ActionInput& input,
                              SettingsSession& session) {
    if (!queued_) {
      const auto reply = session.Button(thread, Control(input), EdgeOf(input.event), input.batch,
                                        ConnectionRetry());
      if (!reply.drafts) return std::unexpected(reply.drafts.error());
      if (!reply.request) return cv::ActionView{.message = u"Request rejected", .offer = {}};
      queued_ = reply.queued;
    }
    if (queued_) {
      return cv::ActionView{.message = u"Request queued. Reopen Stats to refresh.", .offer = {}};
    }
    return Actions(session.View());
  }

  cv::PointerOwner owner_{};
  std::optional<SettingsSession> session_;
  bool queued_ = false;
};

// Idle inspections only check for a transition. Read the live carrier when
// presenting a new offer and on every input, never merely to keep it visible.
enum class Progress : uint8_t { kUnchanged, kRefresh, kExpired, kRejected };

Progress Inspect(const BindPromptView& shown) {
  auto& state = runtime::State();
  const std::scoped_lock lock(state.mutex);
  if (!state.client || state.bind_request != shown.request) return Progress::kExpired;
  const auto status = state.consent.Status();
  if (status == NewGameConsentStatus::kDeclined || status == NewGameConsentStatus::kFailed ||
      status == NewGameConsentStatus::kIncompatible ||
      state.client->State() == gml::archipelago::ConnectionState::kRefused) {
    return Progress::kRejected;
  }
  if (!shown.offer) {
    return status == NewGameConsentStatus::kOffered ? Progress::kRefresh : Progress::kUnchanged;
  }
  if (status == NewGameConsentStatus::kOffered &&
      state.client->IsProposalCurrent(shown.offer->proposal_id) &&
      state.client->IsConnected(shown.offer->connection_id)) {
    return Progress::kUnchanged;
  }
  return Progress::kRefresh;
}

cv::ActionView BindingQuestion(const BindOffer& offer) {
  return {.message = u"Bind this character? Reopen Stats to verify.",
          .confirm_bind = true,
          .offer = u"Seed   " + ue::ToUtf16(offer.room.seed) + u"\nSlot   " +
                   ue::ToUtf16(offer.room.slot_name) + u"\nChecks to merge   " +
                   ue::ToUtf16(std::to_string(offer.unbound_checks))};
}

// A configured endpoint supplies the development form's draft only.
// The waiting view and the explicit binding answer use the same BindPrompt
// contract as a future editable form.
class BindingActions {
 public:
  explicit BindingActions(BindOwner character) : character_(std::move(character)) {}

  [[nodiscard]] Result<cv::ActionView> Apply(ue::GameThread thread, const cv::ActionInput& input) {
    using enum cv::ActionEvent;
    if (input.event == kShow) {
      if (owner_ || input.owner.generation == 0 || CurrentBindOwner(thread) != character_) {
        return Fail("cannot open binding dialog");
      }
      owner_ = input.owner;
      return view_ = {.connect = true, .message = u"Check configured room", .offer = {}};
    }
    if (owner_ != input.owner) return Fail("binding dialog owner changed");
    if (input.event == kHide) {
      CloseRequest(thread);
      owner_.reset();
      return cv::ActionView{};
    }
    if (input.event == kRefresh) return Refresh(thread);
    if (CurrentBindOwner(thread) != character_ || !view_.Shows(input.target)) {
      click_.Reset();
      return Fail("binding action expired");
    }
    // A reconnect can beat the next idle refresh. Never let an older
    // gesture act on or disconnect the replacement proposal.
    if (shown_ && Inspect(*shown_) != Progress::kUnchanged) return Refresh(thread);
    if (!click_.Observe(Control(input), EdgeOf(input.event), input.batch, {})) return view_;
    if (input.target == cv::SettingsAction::kConnect) return Submit(thread);
    return Answer(thread, input.target == cv::SettingsAction::kYes);
  }

 private:
  void CloseRequest(ue::GameThread thread) {
    click_.Reset();
    if (shown_) runtime::DismissBindRequest(thread, character_, shown_->request);
    shown_.reset();
    prompt_ = {};
  }

  cv::ActionView Submit(ue::GameThread thread) {
    auto& state = runtime::State();
    const std::scoped_lock lock(state.mutex);
    if (!state.connection) return view_ = {.message = u"Settings unavailable", .offer = {}};
    const auto& config = *state.connection;
    auto waiting = prompt_.Submit(thread, character_, config.server, config.slot, config.password);
    if (!waiting) return view_ = {.connect = true, .message = u"Request rejected", .offer = {}};
    shown_ = std::move(*waiting);
    return view_ = {.message = u"Connecting. No to cancel.", .cancel_bind = true, .offer = {}};
  }

  [[nodiscard]] Result<cv::ActionView> Refresh(ue::GameThread thread) {
    if (!shown_) return Fail("no pending binding request");
    switch (Inspect(*shown_)) {
      case Progress::kUnchanged:
        return view_;
      case Progress::kExpired:
        return Fail("binding request expired");
      case Progress::kRejected:
        CloseRequest(thread);
        return view_ = {.connect = true, .message = u"Room or slot refused", .offer = {}};
      case Progress::kRefresh:
        break;
    }

    // Even a visually identical replacement offer needs a fresh press.
    click_.Reset();
    auto current = prompt_.Refresh(thread, shown_->request);
    if (!current) return std::unexpected(current.error());
    shown_ = std::move(*current);
    if (shown_->offer) return view_ = BindingQuestion(*shown_->offer);
    return view_ = {.message = u"Connecting. No to cancel.", .cancel_bind = true, .offer = {}};
  }

  [[nodiscard]] Result<cv::ActionView> Answer(ue::GameThread thread, bool yes) {
    if (!shown_) return Fail("no binding view");
    if (yes) {
      const auto confirmed = prompt_.Confirm(thread, *shown_);
      if (!confirmed) return AfterFailure(thread);
      CloseRequest(thread);
      return view_ = {.message = u"Character bound", .offer = {}};
    }
    const auto back = prompt_.Back(thread, *shown_);
    // No on a waiting view cannot decline a proposal that arrived during
    // the press. Refresh to give the player the actual question.
    if (!back && !shown_->offer) return Refresh(thread);
    if (!back) return AfterFailure(thread);
    CloseRequest(thread);
    return view_ = {.connect = true, .message = u"Unbound", .offer = {}};
  }

  cv::ActionView AfterFailure(ue::GameThread thread) {
    // A carrier write, readback or deferred native save can fail after the
    // client commits. Only the same verified unbound owner may try again.
    CloseRequest(thread);
    if (CurrentBindOwner(thread) != character_) {
      return view_ = {.message = u"Check character binding", .offer = {}};
    }
    return view_ = {.connect = true, .message = u"Request expired", .offer = {}};
  }

  BindOwner character_;
  std::optional<cv::PointerOwner> owner_;
  SettingsClick click_;
  BindPrompt prompt_;
  std::optional<BindPromptView> shown_;
  cv::ActionView view_;
};

}  // namespace

cv::PanelCaption ReadStatsPreview(ue::GameThread game_thread) {
  auto caption = ReadCaption(game_thread, true);
  if (!caption.current) return caption;
  if (auto character = CurrentBindOwner(game_thread)) {
    caption.actions = [held = caption.held, actions = std::make_shared<BindingActions>(*character)](
                          ue::GameThread thread,
                          const cv::ActionInput& input) -> Result<cv::ActionView> {
      if (input.event != cv::ActionEvent::kHide && !held(thread)) {
        return Fail("Settings character changed");
      }
      return actions->Apply(thread, input);
    };
  } else {
    caption.actions = [current = caption.current, held = caption.held,
                       actions = std::make_shared<ConfiguredActions>()](
                          ue::GameThread thread,
                          const cv::ActionInput& input) -> Result<cv::ActionView> {
      if (input.event != cv::ActionEvent::kHide && (!held(thread) || !current(thread))) {
        return Fail("Settings character changed");
      }
      return actions->Apply(thread, input);
    };
  }
  return caption;
}

cv::PanelCaption ReadConnectionPanelText(ue::GameThread game_thread) {
  return ReadCaption(game_thread, false);
}

}  // namespace cvap::ap
