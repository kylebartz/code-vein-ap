// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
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

#include "ap/chat_feed.h"
#include "ap/chat_hud.h"
#include "ap/connection_menu.h"
#include "ap/generated.h"
#include "ap/menu_actions.h"
#include "ap/rig.h"
#include "ap/runtime.h"
#include "ap/save_binding.h"
#include "base/entry.h"
#include "base/error.h"
#include "cv/flow.h"
#include "ue/game_thread.h"

namespace cvap::ap::runtime {

constexpr std::string_view kIncompleteBinding =
    "Archipelago: could not complete binding. Reload the character to replay checks";

enum class Confirmation : uint8_t { kExpired, kIncomplete, kBound };

// The named callable keeps the release DLL independent of the build directory.
struct ConfirmProposal {
  uint64_t id;
  std::reference_wrapper<Confirmation> confirmation;

  [[nodiscard]] Result<void> operator()(gml::archipelago::Client& client) const {
    // A superseded proposal is harmless. A later event carries the new proposal.
    if (client.AnswerBind(id, gml::archipelago::BindDecision::kConfirm)) {
      confirmation.get() =
          client.Binding().Bound() ? Confirmation::kBound : Confirmation::kIncomplete;
    }
    return {};
  }
};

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
  auto& [events, reported, diagnostic, chat_request] = state.retired_events.front();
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
                                  const archipelago::SaveBinding& binding) {
  Retire(state, client.Poll());
#ifdef CVAP_DEV
  ++state.identity_generation;
#endif
  client.LoadSave(binding);
  state.seal_received.reset();
  auto events = client.Poll();
  if (client.Binding().save_id != binding.save_id) {
    Retire(state, std::move(events), 0, BindingDiagnostic::kLoadFailed);
    return Fail("Archipelago did not attach the character binding");
  }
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

static void RetireChatRequest(Saves& state) {
  state.chat_open = false;
  ++state.chat_request;
}

void ConnectAttached(Saves& state) {
  if (!state.connection || state.connection_suppressed || state.log_validation ||
      state.log_blocked || state.departing) {
    return;
  }
  const auto& connection = *state.connection;
  RetireChatRequest(state);
  state.client->Connect(connection.server, connection.slot, connection.password);
  gml::mod::CurrentHost().Info("Archipelago: connecting");
}

static void RequestDisconnect(Saves& state, bool keep_save) {
  RetireChatRequest(state);
  const auto& host = gml::mod::CurrentHost();
  if (state.client->RequestDisconnect()) {
    host.Info("Archipelago: disconnect requested");
    return;
  }

  host.Error("Archipelago: could not queue disconnect. Closing the client");
  auto disconnected = std::move(state.client);
  state.last_chat_connection = 0;
  state.chat.Reset();
  Retire(state, disconnected->Poll());
  state.failed_unbound_log.clear();
  // std-exception: performance -- A rejected disconnect must close the existing socket now.
  if (!keep_save) return;

  state.connection_suppressed = true;
  const bool restored = entry::Run("reattaching offline character", [&]() -> Result<void> {
    const auto binding = disconnected->Binding();
    if (state.slot && state.attached_pickup != nullptr) {
      state.blocked_pickup = PickupIdentity{.slot = *state.slot, .save_id = binding.save_id};
    }
    disconnected.reset();
    auto offline = std::make_unique<archipelago::Client>(*state.client_config);
    const auto attached = Attach(state, *offline, binding);
    if (!attached) return attached;
    state.blocked_pickup.reset();
    ReconcilePickup(state, *offline, binding.Bound());
    state.client = std::move(offline);
    state.room_regen.reset();
    state.room_compatible.reset();
    state.room_extra_pickups.reset();
    state.room_oliver_seal.reset();
    state.room_partner.reset();
    return {};
  });
  if (!restored) {
    state.slot.reset();
    state.attached_pickup = nullptr;
    state.attached_goal = nullptr;
    state.attempted = false;
    state.retried_attachment = false;
  }
}

static void CaptureBindingEvents(Saves& state, Confirmation outcome) {
  if (outcome == Confirmation::kExpired) return;
#ifdef CVAP_DEV
  ++state.identity_generation;
#endif
  auto events = state.client->Poll();
  if (events.empty()) return;
  const auto diagnostic = outcome == Confirmation::kBound && !state.snapshot_blocked
                              ? BindingDiagnostic::kFollowUp
                              : BindingDiagnostic::kHandled;
  state.confirmation_events.push_back({.events = std::move(events),
                                       .reported = 0,
                                       .diagnostic = diagnostic,
                                       .chat_request = state.chat_request});
}

// The library proposes a binding before the Connected event that carries the room's slot data,
// in the same Poll (game-mod-libs archipelago/src/client.cc, the Connected handler).
static bool ProposedRoomCompatible(const Saves& state) {
  for (auto index = state.next_event; index < state.events.size(); ++index) {
    if (const auto* connected = std::get_if<ev::Connected>(&state.events[index])) {
      return SlotCompatible(connected->slot_data);
    }
  }
  return false;
}

static void ProposeBinding(ue::GameThread game_thread, Saves& state,
                           const archipelago::event::BindProposed& proposal) {
  // The rig IDs are valid only in Vein's slot in the fixed #19 fixture, the catalog's only in a
  // generated room with the slot data this mod reads.
  const bool rig = RigChecks(state);
  const OwnedChecks owned{.rig = (rig && OwnsPickup(state)) || state.client->Collected(kRigPickup),
                          .generated = (!rig && OwnsPickup(state)) ||
                                       std::ranges::any_of(kReported, [&](Ground placement) {
                                         return state.client->Collected(GroundLocation(placement));
                                       })};
  if (!BindingAllowed(rig, owned, ProposedRoomCompatible(state), proposal.seed, proposal.slot)) {
    if (state.client->AnswerBind(proposal.proposal_id, archipelago::BindDecision::kDecline)) {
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

  entry::Run("binding character to Archipelago", [&]() -> Result<void> {
    // The seed and name can each escape to three bytes per input byte. Allow room for
    // the slot number and changes to the binding's fixed fields (archipelago/SPEC.md).
    auto growth = (3 * (proposal.seed.size() + proposal.slot_name.size())) + 32;
    const auto player_size = std::to_string(proposal.slot).size();
    if (player_size > 2) {
      // Binding replaces the two-byte unbound player (-1) on each unbound pickup receipt.
      const auto binding = state.client->Binding();
      const auto unbound =
          std::ranges::count(binding.pickups, -1, &archipelago::PickupGrant::player);
      growth += (player_size - 2) * static_cast<std::size_t>(unbound);
    }
    const auto proposal_id = proposal.proposal_id;
    auto confirmation = Confirmation::kExpired;
    const auto bound =
        WithBinding(game_thread, growth,
                    ConfirmProposal{.id = proposal_id, .confirmation = std::ref(confirmation)});
    CaptureBindingEvents(state, confirmation);
    if (!bound && confirmation == Confirmation::kBound && state.snapshot_blocked) {
      RequestDisconnect(state, true);
      return Fail("Archipelago could not store the binding in the character. " +
                  bound.error().message);
    }

    if ((!bound || confirmation == Confirmation::kIncomplete) &&
        state.client->AnswerBind(proposal_id, archipelago::BindDecision::kDecline)) {
      RequestDisconnect(state, true);
    }
    if (bound && confirmation == Confirmation::kIncomplete) {
      return Fail(std::string(kIncompleteBinding));
    }
    return bound;
  });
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

// The client only tags Connected with a session-local ID. Other packets follow the
// accepted handshake in dispatch order (research/archipelago-chat.md).
static bool ChatReady(ue::GameThread game_thread, const Saves& state) {
  return state.client && state.slot && state.pickup_eligible && !state.departing &&
         !state.connection_suppressed && !state.snapshot_blocked && !state.log_validation &&
         !state.log_blocked && state.batch_chat_request == state.chat_request &&
         RequireAttachedField(game_thread, *state.slot);
}

static void ObserveChat(ue::GameThread game_thread, Saves& state, const archipelago::Event& event,
                        bool accepted) {
  const bool was_open = std::exchange(state.chat_open, false);
  if (std::holds_alternative<ev::Refused>(event) ||
      std::holds_alternative<ev::BindingProblem>(event)) {
    return;
  }

  if (std::holds_alternative<ev::Connected>(event)) {
    if (!accepted || !ChatReady(game_thread, state) ||
        state.client->State() != archipelago::ConnectionState::kConnected) {
      return;
    }
    state.chat.Observe(event, ChatFeed::Clock::now());
    state.chat_open = true;
    return;
  }

  if (!was_open || !ChatReady(game_thread, state)) return;
  if (std::holds_alternative<ev::Disconnected>(event)) {
    state.chat.Observe(event, ChatFeed::Clock::now());
    return;
  }
  if (std::holds_alternative<ev::PrintJSON>(event)) {
    if (state.client->State() != archipelago::ConnectionState::kConnected) return;
    if (state.chat_travel == ChatTravel::kNone) {
      state.chat.Observe(event, ChatFeed::Clock::now());
    }
  }
  state.chat_open = true;
}

// The first regular exchange after travel cuts off the client's buffered prints.
// It can also contain a new handshake. Dispatch all events in their original order.
static void BeginChatBatch(ue::GameThread game_thread, Saves& state) {
  if (state.chat_travel != ChatTravel::kAwaitingPoll) return;
  state.chat_travel = state.events.empty() ? ChatTravel::kNone : ChatTravel::kDiscardPrints;
  if (!state.chat_open) return;
  state.chat_open = false;
  entry::Run("checking Archipelago chat after travel", [&] {
    state.chat_open = ChatReady(game_thread, state) &&
                      state.client->State() == archipelago::ConnectionState::kConnected;
  });
}

static void ReportEvent(ue::GameThread game_thread, Saves& state, const archipelago::Event& event) {
  bool accepted = false;
  if (const auto* connected = std::get_if<ev::Connected>(&event)) {
    state.chat_open = false;
    // Replacing a failed client suppresses its successor until the next load.
    // Its predecessor's remaining events cannot advance the new client's IDs.
    const bool fresh =
        !state.connection_suppressed && connected->connection_id > state.last_chat_connection;
    if (fresh) state.last_chat_connection = connected->connection_id;
    const bool matches = OnConnected(state, *connected);
    accepted = fresh && matches && connected->team >= 0 && connected->slot > 0 &&
               BoundRoomMatches(RigChecks(state), connected->seed, connected->slot) &&
               (RigChecks(state) || state.room_compatible.value_or(false));
    ArmPendingChecks(state, *connected);
    RefuseIncompatibleRoom(state);
  }
  if (std::holds_alternative<ev::Disconnected>(event)) OnDisconnected(state);
  entry::Run("updating Archipelago chat",
             [&] { ObserveChat(game_thread, state, event, accepted); });
  if (state.snapshot_blocked && std::holds_alternative<ev::SaveBound>(event)) return;
  ReportDiagnostic(event, state.event_diagnostic);
  std::visit([](const auto& value) { Report(value); }, event);
}

ue::Step PollOnGameThread(ue::GameThread game_thread) {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  state.polling_queued = false;
  if (!state.client || !state.slot || !state.connection || state.log_validation ||
      state.log_blocked) {
    state.chat_open = false;
    return ue::Step::kDone;
  }
  if (!cv::InField(game_thread)) {
    state.chat_travel = ChatTravel::kAwaitingPoll;
    return ue::Step::kDone;
  }
  if (state.next_event == state.events.size()) {
    if (state.confirmation_events.empty()) {
      state.events = state.client->Poll();
      state.batch_chat_request = state.chat_request;
      BeginChatBatch(game_thread, state);
      // Even the client's buffer can hold a handshake older than an offline pickup.
      // After an empty poll only later handshakes can arm its notice (research/pickup-ui.md).
      if (state.events.empty()) state.awaiting_connection |= std::exchange(state.awaiting_poll, 0);
      state.event_diagnostic = BindingDiagnostic::kDefault;
    } else {
      state.events = std::move(state.confirmation_events.front().events);
      state.event_diagnostic = state.confirmation_events.front().diagnostic;
      state.batch_chat_request = state.confirmation_events.front().chat_request;
      state.confirmation_events.pop_front();
    }
    state.next_event = 0;
  }
  ShowOutbound(game_thread, state);
  if (state.events.empty()) return ue::Step::kDone;

  const auto& event = state.events[state.next_event++];
  if (const auto* proposal = std::get_if<archipelago::event::BindProposed>(&event)) {
    state.chat_open = false;
    ProposeBinding(game_thread, state, *proposal);
  } else {
    ReportEvent(game_thread, state, event);
    if (const auto* confirmed = std::get_if<ev::CheckConfirmed>(&event)) {
      ConfirmOutbound(state, confirmed->location);
    }
  }
  state.polling_queued = state.next_event < state.events.size();
  if (state.polling_queued) return ue::Step::kMore;

  RetireCurrentEvents(state);
  if (state.chat_travel == ChatTravel::kDiscardPrints) state.chat_travel = ChatTravel::kNone;
  return ue::Step::kDone;
}

void Detach(Saves& state, bool attached) {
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
  state.next_outbound = {};
  state.outbound_wait_ticks = 0;
  state.client->UnloadSave();
  Retire(state, state.client->Poll());
  if (disconnect) RequestDisconnect(state, false);
}

}  // namespace cvap::ap::runtime

namespace cvap::ap {
namespace {

bool CanChangeConnection(const runtime::Saves& state) {
  return state.connection && !state.connection->delivery_rig && state.client &&
         state.pickup_eligible && !state.connection_suppressed;
}

}  // namespace

std::span<const ChatLine> ChatHud::UpdateAttached(ue::GameThread game_thread, ChatSurface surface,
                                                  Clock::time_point now) {
  auto& state = runtime::State();
  const std::scoped_lock lock(state.mutex);
  const auto visible = Update(state.chat, surface, now);
  if (!state.chat_open || state.chat_travel != runtime::ChatTravel::kNone ||
      std::ranges::none_of(visible, [&](const auto& line) {
        return line.needs_names && state.chat.InCurrentRoom(line.entry_id);
      })) {
    return visible;
  }
  if (!runtime::ChatReady(game_thread, state) ||
      state.client->State() != gml::archipelago::ConnectionState::kConnected) {
    state.chat_open = false;
    return visible;
  }
  Resolve(state.chat, *state.client);
  return visible;
}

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

Result<void> RequestMenuDisconnect(ue::GameThread game_thread, const BoundCharacter& shown) {
  if (!MatchesPanel(game_thread, shown)) return Fail("reopen the menu on the active character");
  auto& state = runtime::State();
  const std::scoped_lock lock(state.mutex);
  if (!CanChangeConnection(state)) return Fail("this connection cannot be changed from the menu");
  if (!state.client->RequestDisconnect()) return Fail("could not queue the disconnect");
  runtime::RetireChatRequest(state);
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
  runtime::RetireChatRequest(state);
  state.client->Connect(std::move(server), shown.slot_name, std::move(password));
  return {};
}

}  // namespace cvap::ap
