// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/new_game.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "gml/archipelago/client.h"
#include "gml/archipelago/session.h"

#include "ap/config.h"
#include "ap/generated.h"
#include "base/error.h"

namespace cvap::ap {
namespace {

namespace archipelago = gml::archipelago;
namespace ev = archipelago::event;

// The field menu's rule for a server and password (RequestMenuConnection), and the config's for a
// slot name: no control characters the client would send on.
bool DraftSendable(const Connection& draft) {
  constexpr std::string_view kServerBreaks(" @\t\r\n\0", 6);
  constexpr std::string_view kLineBreaks("\r\n\0", 3);
  return !draft.server.empty() && draft.server.find_first_of(kServerBreaks) == std::string::npos &&
         !draft.slot.empty() && draft.slot.find_first_of(kLineBreaks) == std::string::npos &&
         draft.password.find_first_of(kLineBreaks) == std::string::npos;
}

bool Connected(const archipelago::Client& client) {
  return client.State() == archipelago::ConnectionState::kConnected;
}

// Consent and creation are for a character not made yet: a loaded save is another one's.
bool BeforeCharacter(const archipelago::Client& client) {
  return Connected(client) && client.Binding().save_id.empty();
}

}  // namespace

Result<std::vector<archipelago::Event>> NewGameValidation::Submit(archipelago::Client& client,
                                                                  const Connection& draft) {
  // Even a refused submission ends the earlier request: no permission outlives it.
  Forget();
  if (!client.Binding().save_id.empty()) {
    owns_connection_ = false;  // the connection is the loaded save's now
    return Fail("a character is loaded");
  }
  if (draft.delivery_rig) return Fail("the delivery rig is configured, not chosen at New Game");
  if (!DraftSendable(draft)) return Fail("check the server address, slot and password");

  // Whatever the client buffered answers an earlier request, if any.
  auto earlier = client.Poll();
  // The pinned Connect() can't say whether it queued: counted as ours either way.
  client.Connect(draft.server, draft.slot, draft.password);
  owns_connection_ = true;
  status_ = NewGameStatus::kValidating;
  return earlier;
}

void NewGameValidation::OnConnected(const ev::Connected& connected, Provenance provenance) {
  const NewGameRoom room{
      .seed = connected.seed, .slot = connected.slot, .slot_name = connected.slot_name};
  if (status_ == NewGameStatus::kValidating || status_ == NewGameStatus::kUnverified) {
    room_ = room;
    connection_id_ = connected.connection_id;
    if (provenance != Provenance::kCurrentRequest) {
      status_ = NewGameStatus::kUnverified;
    } else if (!BindingAllowed(false, {}, SlotCompatible(connected.slot_data), room.seed,
                               room.slot)) {
      status_ = NewGameStatus::kIncompatible;
    } else {
      status_ = NewGameStatus::kValidated;
    }
    return;
  }
  // Consent covers the one connection it was given on.
  const bool live = status_ == NewGameStatus::kValidated || status_ == NewGameStatus::kConsented ||
                    status_ == NewGameStatus::kCreating || status_ == NewGameStatus::kAdopted;
  if (live && (connected.connection_id != connection_id_ || room != room_)) Invalidate();
}

void NewGameValidation::Observe(const archipelago::Event& event, Provenance provenance) {
  if (const auto* connected = std::get_if<ev::Connected>(&event)) {
    OnConnected(*connected, provenance);
    return;
  }
  const bool waiting = status_ == NewGameStatus::kValidating;
  const bool answered = status_ == NewGameStatus::kUnverified ||
                        status_ == NewGameStatus::kValidated ||
                        status_ == NewGameStatus::kConsented ||
                        status_ == NewGameStatus::kCreating || status_ == NewGameStatus::kAdopted;
  if (std::holds_alternative<ev::Refused>(event)) {
    if (waiting) status_ = NewGameStatus::kRefused;
    if (answered) Invalidate();
  } else if (std::holds_alternative<ev::Disconnected>(event)) {
    // While validating the library is still retrying; after an answer, the room is gone.
    if (answered) Invalidate();
  } else if (const auto* bound = std::get_if<ev::SaveBound>(&event)) {
    if (status_ != NewGameStatus::kAdopted || bound->binding.save_id != save_id_) return;
    const NewGameRoom room{.seed = bound->binding.seed,
                           .slot = bound->binding.slot,
                           .slot_name = bound->binding.slot_name};
    if (room == room_) {
      status_ = NewGameStatus::kBound;
    } else {
      Invalidate();
    }
  }
}

Result<void> NewGameValidation::Consent(const archipelago::Client& client,
                                        const NewGameRoom& shown) {
  if (status_ != NewGameStatus::kValidated || shown != room_) {
    return Fail("the room shown is not this request's validated room");
  }
  if (!BeforeCharacter(client)) {
    Invalidate();
    return Fail("the room disconnected or a character was loaded before consent");
  }
  status_ = NewGameStatus::kConsented;
  return {};
}

Result<void> NewGameValidation::BeginCreation(const archipelago::Client& client) {
  if (status_ != NewGameStatus::kConsented) return Fail("no consent for a new character");
  if (!BeforeCharacter(client)) {
    Invalidate();
    return Fail("the room disconnected or a character was loaded before creation");
  }
  status_ = NewGameStatus::kCreating;
  return {};
}

Result<void> NewGameValidation::AdoptCharacter(std::string save_id) {
  if (status_ != NewGameStatus::kCreating || save_id.empty()) {
    return Fail("no New Game creation is waiting for its character");
  }
  save_id_ = std::move(save_id);
  status_ = NewGameStatus::kAdopted;
  return {};
}

Result<bool> NewGameValidation::Answer(archipelago::Client& client,
                                       const ev::BindProposed& proposal) {
  if (status_ != NewGameStatus::kAdopted) return Fail("no consented New Game character");
  const auto binding = client.Binding();
  if (binding.save_id != save_id_ || binding.Bound()) {
    Invalidate();
    return Fail("another character is loaded");
  }
  if (!Connected(client)) {
    Invalidate();
    return Fail("the room disconnected before binding");
  }
  const NewGameRoom proposed{
      .seed = proposal.seed, .slot = proposal.slot, .slot_name = proposal.slot_name};
  if (proposed != room_) {
    // False only if the proposal had already expired: either way it can't bind.
    (void)client.AnswerBind(proposal.proposal_id, archipelago::BindDecision::kDecline);
    Invalidate();
    return Fail("the room changed after consent");
  }
  // False: superseded or already answered. A current proposal comes as a later event.
  return client.AnswerBind(proposal.proposal_id, archipelago::BindDecision::kConfirm);
}

Result<void> NewGameValidation::Cancel(archipelago::Client& client) {
  // A character exists: its binding is the runtime's, not a New Game draft's.
  if (status_ == NewGameStatus::kAdopted || status_ == NewGameStatus::kBound) {
    return Fail("the new character already exists");
  }
  const bool disconnect = owns_connection_ && client.Binding().save_id.empty();
  Forget();
  owns_connection_ = false;
  if (disconnect && !client.RequestDisconnect()) return Fail("could not queue the disconnect");
  return {};
}

std::optional<NewGameRoom> NewGameValidation::Room() const {
  switch (status_) {
    case NewGameStatus::kValidated:
    case NewGameStatus::kConsented:
    case NewGameStatus::kCreating:
    case NewGameStatus::kAdopted:
    case NewGameStatus::kBound:
      return room_;
    default:
      return std::nullopt;
  }
}

void NewGameValidation::Invalidate() {
  Forget();
  status_ = NewGameStatus::kInvalidated;
}

void NewGameValidation::Forget() {
  status_ = NewGameStatus::kIdle;
  room_ = {};
  connection_id_ = 0;
  save_id_.clear();
}

}  // namespace cvap::ap
