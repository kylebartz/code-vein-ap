// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "gml/archipelago/client.h"
#include "gml/archipelago/items.h"
#include "gml/archipelago/session.h"
#include "gml/mod.h"

#include "ap/connection_menu.h"
#include "ap/generated.h"
#include "ap/menu_actions.h"
#include "ap/new_game.h"
#include "ap/rig.h"
#include "ap/runtime.h"
#include "ap/save_binding.h"
#include "base/entry.h"
#include "base/error.h"
#include "cv/flow.h"
#include "cv/grants.h"
#include "ue/game_thread.h"

namespace cvap::ap::runtime {

// Polls `client`, first giving every event to the attached character's consent in Poll order,
// whatever then happens to the batch (handled, retired or reported).
static std::vector<archipelago::Event> PollFor(NewGameConsent& consent,
                                               archipelago::Client& client) {
  auto events = client.Poll();
  for (const auto& event : events) consent.Observe(client, event);
  return events;
}

void ReportDiagnostic(const archipelago::Event& event, BindingDiagnostic diagnostic) {
  const auto& host = gml::mod::CurrentHost();
  if (const auto* problem = std::get_if<ev::BindingProblem>(&event)) {
    if (problem->kind == ev::BindingProblem::Kind::kSeedMismatch) {
      host.Error("Archipelago: this character belongs to a different room seed");
    } else {
      host.Error("Archipelago: this character belongs to a different room slot");
    }
  }
  const auto* log = std::get_if<ev::Log>(&event);
  // Library diagnostics can contain the configured URL or server-supplied text.
  if (log == nullptr || log->level == ev::Log::Level::kInfo) return;
  // The pinned library uses this diagnostic for both phases of Client::AnswerCurrentBind.
  if (diagnostic == BindingDiagnostic::kLoadFailed &&
      log->text == "could not complete the Archipelago save load") {
    return;
  }
  if ((diagnostic == BindingDiagnostic::kHandled || diagnostic == BindingDiagnostic::kFollowUp) &&
      log->text == "could not complete the Archipelago binding decision") {
    if (diagnostic == BindingDiagnostic::kFollowUp) {
      host.Error("Archipelago: character bound. A follow-up step failed. Reload to retry checks");
    }
    return;
  }
  host.Error("Archipelago: client warning. Check connection settings and check-log access");
}

void ReportDiagnostics(const std::vector<archipelago::Event>& events, std::size_t first,
                       std::size_t last, BindingDiagnostic diagnostic) {
  for (std::size_t index = first; index < last; ++index) {
    ReportDiagnostic(events[index], diagnostic);
  }
}

static ue::Step RetireOnGameThread(ue::GameThread game_thread) {
  game_thread.Check();
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  auto& [events, reported, diagnostic] = state.retired_events.front();
  const auto remaining = events.size() - std::min(events.size(), kEventsPerStep);
  ReportDiagnostics(events, std::max(reported, remaining), events.size(), diagnostic);
  events.resize(remaining);
  if (events.empty()) state.retired_events.pop_front();
  state.retiring_queued = !state.retired_events.empty();
  return state.retiring_queued ? ue::Step::kMore : ue::Step::kDone;
}

void ScheduleRetirement(Saves& state) {
  if (!state.retired_events.empty() && !state.retiring_queued) {
    state.retiring_queued =
        ue::QueueOnGameThread("retire Archipelago events", &RetireOnGameThread).has_value();
  }
}

static void Retire(Saves& state, std::vector<archipelago::Event> batch, std::size_t reported = 0,
                   BindingDiagnostic diagnostic = BindingDiagnostic::kDefault) {
  if (batch.empty()) return;
  state.retired_events.push_back(
      {.events = std::move(batch), .reported = reported, .diagnostic = diagnostic});
  ScheduleRetirement(state);
}

void RetireCurrentEvents(Saves& state) {
  Retire(state, std::exchange(state.events, {}), std::exchange(state.next_event, 0),
         std::exchange(state.event_diagnostic, BindingDiagnostic::kDefault));
}

[[nodiscard]] Result<void> Attach(Saves& state, archipelago::Client& client,
                                  const archipelago::SaveBinding& binding,
                                  NewGameConsent& consent) {
  Retire(state, PollFor(consent, client));
#ifdef CVAP_DEV
  ++state.identity_generation;
#endif
  ++state.bind_generation;
  state.pending_room.reset();
  state.binding_active = false;
  client.LoadSave(binding);
  state.seal_received.reset();
  // Every verified attachment, bound or not: a bound one leaves nothing tracked, so no earlier
  // attachment's permission carries over; an unbound one keeps the client's connection.
  const auto tracked = consent.Track(client, binding.save_id);
  auto events = PollFor(consent, client);
  if (client.Binding().save_id != binding.save_id) {
    Retire(state, std::move(events), 0, BindingDiagnostic::kLoadFailed);
    return Fail("Archipelago did not attach the character binding");
  }
  if (!binding.Bound() && !tracked) {
    Retire(state, std::move(events));
    return std::unexpected(tracked.error());
  }
  state.binding_active = binding.Bound();
  RestoreOutbound(state, client);
  state.log_blocked = !binding.Bound() && state.failed_unbound_log == binding.save_id;
  if (!state.log_blocked) state.failed_unbound_log.clear();
  if (!binding.Bound() && !events.empty()) {
    state.log_validation = LogValidation{.events = std::move(events), .save_id = binding.save_id};
  } else {
    Retire(state, std::move(events));
  }
  return {};
}

void ConnectAttached(Saves& state) {
  // An unbound character connects only on the player's explicit request.
  // Even the right server can be configured with the wrong kind of checks.
  if (!state.connection || !state.pickup_eligible || state.connection_suppressed ||
      state.log_validation || state.log_blocked || state.departing ||
      !state.client->Binding().Bound()) {
    return;
  }
  const auto& connection = *state.connection;
  state.client->Connect(connection.server, connection.slot, connection.password);
  gml::mod::CurrentHost().Info("Archipelago: connecting");
}

static void RequestDisconnect(Saves& state, bool keep_save) {
  state.pending_room.reset();
  const auto& host = gml::mod::CurrentHost();
  if (state.client->RequestDisconnect()) {
    host.Info("Archipelago: disconnect requested");
    return;
  }

  host.Error("Archipelago: could not queue disconnect. Closing the client");
  auto disconnected = std::move(state.client);
  state.consent = NewGameConsent{};
  state.bind_request.reset();
  Retire(state, disconnected->Poll());
  state.failed_unbound_log.clear();
  // std-exception: performance -- A rejected disconnect must close the existing socket now.
  if (!keep_save) return;

  state.connection_suppressed = true;
  const bool restored = entry::Run("reattaching offline character", [&]() -> Result<void> {
    const auto binding = disconnected->Binding();
    if (state.slot && state.attached_pickup) {
      state.blocked_pickup = PickupIdentity{.slot = *state.slot, .save_id = binding.save_id};
    }
    disconnected.reset();
    auto offline = std::make_unique<archipelago::Client>(*state.client_config);
    // The new client's own consent, observing from its first Poll; the old one's request ends.
    NewGameConsent consent(ConsentMode(state));
    const auto attached = Attach(state, *offline, binding, consent);
    if (!attached) return attached;
    state.blocked_pickup.reset();
    ReconcilePickup(state, *offline, binding.Bound());
    state.client = std::move(offline);
    state.consent = std::move(consent);
    state.bind_request.reset();
    state.room_regen.reset();
    state.room_compatible.reset();
    state.room_extra_pickups.reset();
    state.room_oliver_seal.reset();
    state.room_partner.reset();
    return {};
  });
  if (!restored) {
    state.slot.reset();
    state.attached_pickup.reset();
    state.attached_goal = nullptr;
    state.attempted = false;
    state.retried_attachment = false;
  }
}

#ifdef CVAP_DEV
void DismissBindRequest(ue::GameThread thread, const BindOwner& owner, const BindRequest& request) {
  thread.Check();
  auto& state = State();
  const std::scoped_lock lock(state.mutex);
  if (state.bind_generation != owner.generation || state.bind_request != request ||
      request.save_id != owner.save_id || !AwaitingConsent(state) || state.snapshot_blocked) {
    return;
  }
  // ProposeBinding already disconnected a declined room. It keeps the request
  // until the dialog can show the refusal instead of treating it as expired.
  state.bind_request.reset();
  if (state.consent.Status() != NewGameConsentStatus::kDeclined) RequestDisconnect(state, true);
}
#endif

static void CaptureBindingEvents(Saves& state, bool committed) {
#ifdef CVAP_DEV
  ++state.identity_generation;
#endif
  auto events = PollFor(state.consent, *state.client);
  if (events.empty()) return;
  const auto diagnostic = committed && !state.snapshot_blocked ? BindingDiagnostic::kFollowUp
                                                               : BindingDiagnostic::kHandled;
  state.confirmation_events.push_back(
      {.events = std::move(events), .reported = 0, .diagnostic = diagnostic});
}

// The checks the character holds, in the rig's IDs or the catalog's, as BindingAllowed weighs
// them.
static OwnedChecks Owned(const Saves& state, bool rig) {
  return {.rig = (rig && OwnsPickup(state)) || state.client->Collected(kRigPickup),
          .generated = (!rig && OwnsPickup(state)) ||
                       std::ranges::any_of(ReportedPlacements(), [&](Ground placement) {
                         return state.client->Collected(GroundLocation(placement));
                       })};
}

// The library proposes a binding before the Connected event that carries the room's slot data,
// in the same Poll (game-mod-libs archipelago/src/client.cc, the Connected handler), or, for a
// save loaded while connected, on the connection already up: the consent paired it with that
// room when it observed the Poll.
static bool ProposedRoomCompatible(const Saves& state) {
  for (auto index = state.next_event; index < state.events.size(); ++index) {
    if (const auto* connected = std::get_if<ev::Connected>(&state.events[index])) {
      return SlotCompatible(connected->slot_data);
    }
  }
  return state.consent.Status() == NewGameConsentStatus::kOffered;
}

static void ProposeBinding(ue::GameThread /*game_thread*/, Saves& state,
                           const archipelago::event::BindProposed& proposal) {
  // The rig IDs are valid only in Vein's slot in the fixed #19 fixture, the catalog's only in a
  // generated room with the slot data this mod reads.
  // The events run a step at a time after the consent observed the whole Poll: a proposal the
  // library can no longer answer was replaced (a newer one, a reload, another connection), and
  // declining or disconnecting for it would act on its replacement.
  if (!state.client->IsProposalCurrent(proposal.proposal_id)) return;
  const bool rig = RigChecks(state);
  const auto owned = Owned(state, rig);
  if (!DisplayableRoom(proposal.seed, proposal.slot, proposal.slot_name) ||
      !BindingAllowed(rig, owned, ProposedRoomCompatible(state), proposal.seed, proposal.slot)) {
    const auto declined = state.consent.Decline(*state.client);
    if (declined) {
      RequestDisconnect(state, true);
      const auto& host = gml::mod::CurrentHost();
      if (owned.generated && (rig || owned.rig)) {
        host.Error(
            "Archipelago: this character holds a generated room's check and cannot bind to the "
            "delivery rig");
      } else if (rig || owned.rig) {
        host.Error("Archipelago: the delivery rig requires the Vein slot");
      } else {
        host.Error(
            "Archipelago: this character cannot bind to this room. Check that the room "
            "was generated for this mod version");
      }
    }
    return;
  }

  // A valid proposal waits for the player's answer to the offer (PendingBindOffer).
}

// The owned checks as ProposeBinding weighs them, for the offer as it stands now.
static bool OfferAllowed(const Saves& state, const BindOffer& offer) {
  const bool rig = RigChecks(state);
  const auto owned = Owned(state, rig);
  // NewGameConsent already required compatible slot data for the offer's connection.
  return BindingAllowed(rig, owned, true, offer.room.seed, offer.room.slot);
}

// A save can change without its native slot number changing. ReadMenuIdentity rechecks the
// live carrier, the attachment, the field and the snapshot and check-log barriers.
static bool Bindable(ue::GameThread game_thread, const Saves& state) {
  return state.connection && AwaitingConsent(state) &&
         std::holds_alternative<UnboundCharacter>(ReadMenuIdentity(game_thread));
}

static std::optional<BindOffer> CurrentOffer(ue::GameThread game_thread, const Saves& state) {
  if (!state.bind_request || !Bindable(game_thread, state)) return std::nullopt;
  auto offer = state.consent.Offer(*state.client);
  if (offer && !OfferAllowed(state, *offer)) return std::nullopt;
  return offer;
}

static std::size_t BindingGrowth(const Saves& state, const BindOffer& shown) {
  // The seed and name can each escape to three bytes per input byte. Allow room for
  // the slot number and changes to the binding's fixed fields (archipelago/SPEC.md).
  auto growth = (3 * (shown.room.seed.size() + shown.room.slot_name.size())) + 32;
  const auto player_size = std::to_string(shown.room.slot).size();
  if (player_size > 2) {
    // Binding replaces the two-byte unbound player (-1) on each unbound pickup receipt.
    const auto binding = state.client->Binding();
    const auto unbound = std::ranges::count(binding.pickups, -1, &archipelago::PickupGrant::player);
    growth += (player_size - 2) * static_cast<std::size_t>(unbound);
  }
  return growth;
}

static void ActivateBinding(Saves& state, const BindOffer& shown) {
  state.binding_active = true;
  state.bind_request.reset();
  // Connected may already have gone through the queue while the player read the offer.
  // Activate its settings exactly once, only after publishing the matching binding.
  if (state.pending_room && state.pending_room->connection_id == shown.connection_id) {
    OnConnected(state, *state.pending_room);
    ArmPendingChecks(state, *state.pending_room);
  }
  state.pending_room.reset();
}

// WithBinding invalidates the carrier before calling us. Republish it on refusal only if
// this same save is still unbound. A failed publication after commit blocks play even if
// the library has already merged earlier checks.
static Result<void> ConfirmOffer(ue::GameThread game_thread, Saves& state, const BindOffer& shown) {
  bool committed = false;
  std::optional<Error> refusal;
  const auto apply = [&](archipelago::Client& client) -> Result<void> {
    const auto taken = state.consent.Confirm(client, shown);
    if (taken && *taken) {
      committed = true;
      return {};
    }
    refusal = taken ? Error{.message = "the offer is no longer current"} : taken.error();
    const auto after = client.Binding();
    if (after.Bound() || after.save_id != shown.save_id) return std::unexpected(*refusal);
    return {};
  };
  const auto request = state.bind_request;
  const auto published = WithBinding(game_thread, BindingGrowth(state, shown), apply);
  if (committed || refusal) CaptureBindingEvents(state, committed);
  if (state.snapshot_blocked) {
    // Invalidation can fail before the client commits. Retire only this request,
    // leaving the save blocked even after the dialog closes.
    if (request && state.bind_request == request) {
      state.bind_request.reset();
      RequestDisconnect(state, true);
    }
    if (committed) return Fail("Archipelago could not store the binding in the character");
  }
  // A deferred native save can fail after the live carrier was published.
  if (committed) ActivateBinding(state, shown);
  if (!published) return published;
  if (refusal) return std::unexpected(*refusal);
  return {};
}

template <typename Event>
static void Report(const Event& event) {
  const auto& host = gml::mod::CurrentHost();
  if constexpr (std::is_same_v<Event, ev::Connected>) {
    host.Info("Archipelago: connected as slot {}", event.slot);
  } else if constexpr (std::is_same_v<Event, ev::Disconnected>) {
    host.Info("Archipelago: disconnected");
  } else if constexpr (std::is_same_v<Event, ev::Refused>) {
    host.Error("Archipelago: room refused the connection. Check your slot and password");
  } else if constexpr (std::is_same_v<Event, ev::SaveBound>) {
    host.Info("Archipelago: character bound to slot {}, {} offline checks merged",
              event.binding.slot, event.merged_checks);
  } else if constexpr (std::is_same_v<Event, ev::CheckConfirmed>) {
    host.Info("Archipelago: confirmed check {}", event.location);
  } else if constexpr (std::is_same_v<Event, ev::ServerRollback>) {
    host.Error("Archipelago: the room lost progress. Ask the host to restore its latest save");
  } else if constexpr (std::is_same_v<Event, ev::ServerRollbackResolved>) {
    host.Info("Archipelago: room progress restored");
  }
}

// A bound character stays offline in a generated room whose slot data it can't read, so it gets
// no item it might misread. An unbound one was declined at its proposal.
static void RefuseIncompatibleRoom(Saves& state) {
  if (RigChecks(state) || state.room_compatible.value_or(true) ||
      !state.client->Binding().Bound()) {
    return;
  }
  gml::mod::CurrentHost().Error(
      "Archipelago: the room's slot data does not match this mod version. Staying offline");
  // Until the next character load, as for a disconnect that could not be queued.
  state.connection_suppressed = true;
  RequestDisconnect(state, true);
}

// MultiServer.on_goal_achieved sends this typed PrintJSON on the first accepted win.
// A local Goal() call or an Oliver reward check alone says nothing about server acceptance.
static void ObserveGoal(Saves& state, const ev::PrintJSON& message) {
  if (message.type == "Goal" && state.goal_notice == GoalNotice::kWaiting && state.goal_team >= 0 &&
      state.goal_slot > 0 && message.team == state.goal_team && message.slot == state.goal_slot &&
      state.pickup_eligible && !state.connection_suppressed && !state.snapshot_blocked &&
      !state.departing) {
    state.goal_notice = GoalNotice::kPending;
  }
}

static void ShowGoal(ue::GameThread game_thread, Saves& state) {
  if (state.goal_notice != GoalNotice::kPending || state.departing || state.snapshot_blocked ||
      !state.pickup_eligible || !RequireAttachedField(game_thread, *state.slot) ||
      !cv::GrantReady(game_thread) || !cv::FieldNoticeReady(game_thread)) {
    return;
  }
  state.goal_notice = GoalNotice::kConsumed;
  entry::Run("showing the Archipelago goal",
             [&] { return cv::ShowFieldNotice(game_thread, u"Archipelago goal complete!"); });
}

// Only the attached binding's own problem is told, and a later connection drops it untold.
static void NoteLoadProblem(Saves& state, const archipelago::Event& event) {
  if (std::holds_alternative<ev::Connected>(event) && state.load_notice == LoadNotice::kOtherRoom) {
    state.load_notice = LoadNotice::kNone;
  }
  const auto* problem = std::get_if<ev::BindingProblem>(&event);
  if (problem == nullptr || state.load_notice != LoadNotice::kNone) return;
  const auto binding = state.client->Binding();
  if (problem->save_seed == binding.seed && problem->save_slot == binding.slot) {
    state.load_notice = LoadNotice::kOtherRoom;
  }
}

static void ReportEvent(Saves& state, archipelago::Event& event) {
  NoteLoadProblem(state, event);
  if (auto* connected = std::get_if<ev::Connected>(&event);
      connected != nullptr && state.client->IsConnected(connected->connection_id)) {
    if (state.binding_active) {
      OnConnected(state, *connected);
      ArmPendingChecks(state, *connected);
      RefuseIncompatibleRoom(state);
    } else if (state.bind_request) {
      // Keep the handshake with the attachment. Reporting below reads only the slot number.
      state.pending_room = std::move(*connected);
    }
  }
  if (std::holds_alternative<ev::Disconnected>(event)) {
    state.pending_room.reset();
    OnDisconnected(state);
  }
  if (const auto* message = std::get_if<ev::PrintJSON>(&event)) ObserveGoal(state, *message);
  if (state.snapshot_blocked && std::holds_alternative<ev::SaveBound>(event)) return;
  ReportDiagnostic(event, state.event_diagnostic);
  std::visit([](const auto& value) { Report(value); }, event);
}

ue::Step PollOnGameThread(ue::GameThread game_thread) {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  state.polling_queued = false;
  if (!state.client || !state.slot || !state.connection || state.log_validation ||
      state.log_blocked || !cv::InField(game_thread)) {
    return ue::Step::kDone;
  }
  if (state.next_event == state.events.size()) {
    if (state.confirmation_events.empty()) {
      state.events = PollFor(state.consent, *state.client);
      // Even the client's buffer can hold a handshake older than an offline pickup.
      // After an empty poll only later handshakes can arm its notice (research/pickup-ui.md).
      if (state.events.empty()) state.awaiting_connection |= std::exchange(state.awaiting_poll, {});
      state.event_diagnostic = BindingDiagnostic::kDefault;
    } else {
      state.events = std::move(state.confirmation_events.front().events);
      state.event_diagnostic = state.confirmation_events.front().diagnostic;
      state.confirmation_events.pop_front();
    }
    state.next_event = 0;
  }
  ShowOutbound(game_thread, state);
  ShowGoal(game_thread, state);
  if (state.events.empty()) return ue::Step::kDone;

  auto& event = state.events[state.next_event++];
  if (const auto* proposal = std::get_if<archipelago::event::BindProposed>(&event)) {
    ProposeBinding(game_thread, state, *proposal);
  } else {
    ReportEvent(state, event);
    if (const auto* confirmed = std::get_if<ev::CheckConfirmed>(&event)) {
      ConfirmOutbound(state, confirmed->location);
    }
  }
  state.polling_queued = state.next_event < state.events.size();
  if (state.polling_queued) return ue::Step::kMore;

  RetireCurrentEvents(state);
  return ue::Step::kDone;
}

void Detach(Saves& state, bool attached) {
  state.binding_active = false;
  state.pending_room.reset();
  const bool disconnect = attached && state.connection;
  // The next character waits for its own connection's option, not this one's, even before the
  // queued Disconnected event is handled.
  if (disconnect) {
    state.room_regen.reset();
    state.room_compatible.reset();
    state.room_extra_pickups.reset();
    state.room_oliver_seal.reset();
    state.room_partner.reset();
  }
  ResetDelivery(state);
  // Another character's notices, or another slot's, are not this one's.
  state.awaiting_poll = 0;
  state.awaiting_connection = 0;
  state.awaiting_confirmation = 0;
  state.outbound.clear();
  state.outbound_wait_ticks = 0;
  state.client->UnloadSave();
  Retire(state, PollFor(state.consent, *state.client));
  if (disconnect) RequestDisconnect(state, false);
}

}  // namespace cvap::ap::runtime

namespace cvap::ap {
namespace {

bool CanChangeConnection(const runtime::Saves& state) {
  return state.connection && !state.connection->delivery_rig && state.client &&
         state.binding_active && !state.snapshot_blocked && state.pickup_eligible &&
         !state.connection_suppressed;
}

}  // namespace

std::string_view MenuServerStatus(ue::GameThread game_thread, const BoundCharacter& shown) {
  if (!MatchesPanel(game_thread, shown)) return "Unavailable";
  auto& state = runtime::State();
  const std::scoped_lock lock(state.mutex);
  if (!CanChangeConnection(state)) return "Unavailable";
  using gml::archipelago::ConnectionState;
  switch (state.client->State()) {
    case ConnectionState::kConnected:
      return "Connected";
    case ConnectionState::kConnecting:
      return "Connecting";
    case ConnectionState::kDisconnected:
      return "Disconnected";
    case ConnectionState::kRefused:
      return "Connection refused";
  }
  return "Unavailable";
}

[[nodiscard]] static std::optional<BindOwner> OwnerOfForm(ue::GameThread game_thread,
                                                          const runtime::Saves& state) {
  if (!runtime::Bindable(game_thread, state)) return std::nullopt;
  return BindOwner{.save_id = state.client->Binding().save_id, .generation = state.bind_generation};
}

std::optional<BindOwner> CurrentBindOwner(ue::GameThread game_thread) {
  game_thread.Check();
  auto& state = runtime::State();
  const std::scoped_lock lock(state.mutex);
  return OwnerOfForm(game_thread, state);
}

std::optional<BindOffer> PendingBindOffer(ue::GameThread game_thread) {
  game_thread.Check();
  auto& state = runtime::State();
  const std::scoped_lock lock(state.mutex);
  return runtime::CurrentOffer(game_thread, state);
}

std::optional<BindOffer> PendingBindOffer(ue::GameThread game_thread, const BindRequest& request) {
  game_thread.Check();
  auto& state = runtime::State();
  const std::scoped_lock lock(state.mutex);
  if (state.bind_request != request) return std::nullopt;
  return runtime::CurrentOffer(game_thread, state);
}

Result<void> ConfirmBindOffer(ue::GameThread game_thread, const BindOffer& shown) {
  game_thread.Check();
  auto& state = runtime::State();
  const std::scoped_lock lock(state.mutex);
  const auto offer = runtime::CurrentOffer(game_thread, state);
  // A stale window's yes changes nothing: the current offer, if any, stays for its own prompt.
  if (!offer || !(*offer == shown)) return Fail("the offer is no longer current");
  return runtime::ConfirmOffer(game_thread, state, shown);
}

Result<void> DeclineBindOffer(ue::GameThread game_thread, const BindOffer& shown) {
  game_thread.Check();
  auto& state = runtime::State();
  const std::scoped_lock lock(state.mutex);
  // A stale window's no changes nothing, as its yes doesn't: a newer offer stays.
  const auto offer = runtime::CurrentOffer(game_thread, state);
  if (!offer || !(*offer == shown)) return Fail("the offer is no longer current");
  const auto declined = state.consent.Decline(*state.client);
  if (!declined) return declined;
  // No retry by itself: the player asks again. A disconnect that can't queue closes the client.
  state.bind_request.reset();
  runtime::RequestDisconnect(state, true);
  return {};
}

Result<void> CancelBindRequest(ue::GameThread game_thread, const BindRequest& request) {
  game_thread.Check();
  auto& state = runtime::State();
  const std::scoped_lock lock(state.mutex);
  if (state.bind_request != request || !runtime::Bindable(game_thread, state) ||
      state.client->Binding().save_id != request.save_id || state.consent.Offer(*state.client)) {
    return Fail("the request is no longer current");
  }
  // Back before any offer: end the request's connection. A proposal still unpaired expires with
  // it (no offer pairs with a connection that is no longer the latest), so none is declined here.
  state.bind_request.reset();
  runtime::RequestDisconnect(state, true);
  return {};
}

Result<BindRequest> RequestUnboundConnection(ue::GameThread game_thread, const BindOwner& shown,
                                             std::string server, std::string slot_name,
                                             std::string password) {
  game_thread.Check();
  auto& state = runtime::State();
  const std::scoped_lock lock(state.mutex);
  if (OwnerOfForm(game_thread, state) != shown) {
    return Fail("reopen the form on the active unbound character");
  }
  // Any new submission ends the earlier one first, offered or still waiting, even if this one
  // then fails: the earlier request's proposal can no longer be offered (NewGameConsent's caller
  // contract), and its waiting window can't cancel this one.
  state.bind_request.reset();
  const auto declined = state.consent.Decline(*state.client);
  if (!declined) return std::unexpected(declined.error());
  if (server.empty() || server.find_first_of(" @\t\r\n\0", 0, 6) != std::string::npos ||
      slot_name.empty() || slot_name.find_first_of("\r\n\0", 0, 3) != std::string::npos ||
      password.find_first_of("\r\n\0", 0, 3) != std::string::npos) {
    // The earlier request's connection ends with it (the same fallback as Back).
    runtime::RequestDisconnect(state, true);
    return Fail("check the server address, slot and password");
  }
  if (!state.client->RequestConnect(std::move(server), std::move(slot_name), std::move(password))) {
    runtime::RequestDisconnect(state, true);
    return Fail("could not queue the connection");
  }
  state.consent.Retry();
  state.connection_suppressed = false;
  state.bind_request =
      BindRequest{.save_id = state.client->Binding().save_id, .sequence = ++state.bind_requests};
  return *state.bind_request;
}

Result<void> RequestMenuDisconnect(ue::GameThread game_thread, const BoundCharacter& shown) {
  if (!MatchesPanel(game_thread, shown)) return Fail("reopen the menu on the active character");
  auto& state = runtime::State();
  const std::scoped_lock lock(state.mutex);
  if (!CanChangeConnection(state)) return Fail("this connection cannot be changed from the menu");
  if (!state.client->RequestDisconnect()) return Fail("could not queue the disconnect");
  return {};
}

Result<void> RequestMenuConnection(ue::GameThread game_thread, const BoundCharacter& shown,
                                   std::string server, std::string password) {
  if (!MatchesPanel(game_thread, shown)) return Fail("reopen the menu on the active character");
  if (server.empty() || server.find_first_of(" @\t\r\n\0", 0, 6) != std::string::npos ||
      password.find_first_of("\r\n\0", 0, 3) != std::string::npos) {
    return Fail("check the server address and password");
  }
  auto& state = runtime::State();
  const std::scoped_lock lock(state.mutex);
  if (!CanChangeConnection(state)) return Fail("this connection cannot be changed from the menu");
  if (!state.client->RequestConnect(std::move(server), shown.slot_name, std::move(password))) {
    return Fail("could not queue the connection request");
  }
  return {};
}

}  // namespace cvap::ap
