// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/new_game.h"

#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <variant>

#include "gml/archipelago/client.h"
#include "gml/archipelago/items.h"
#include "gml/archipelago/session.h"

#include "ap/connection_menu.h"
#include "ap/generated.h"
#include "base/error.h"

namespace cvap::ap {

namespace archipelago = gml::archipelago;
namespace ev = archipelago::event;

namespace {

NewGameRoom RoomOf(const archipelago::SaveBinding& binding) {
  return {.seed = binding.seed, .slot = binding.slot, .slot_name = binding.slot_name};
}

}  // namespace

Result<void> NewGameConsent::Track(const archipelago::Client& client, std::string save_id) {
  ++generation_;
  save_id_.clear();
  end_ = NewGameConsentStatus::kIdle;
  confirmed_.reset();
  const auto binding = client.Binding();
  if (save_id.empty() || binding.save_id != save_id || binding.Bound()) {
    proposal_.reset();
    return Fail("the new character's save is not the loaded unbound save");
  }

  // A proposal already made for this save stays, under this generation: it isn't consent.
  if (proposal_ && proposal_->offer.save_id == save_id) {
    proposal_->offer.generation = generation_;
  } else {
    proposal_.reset();
  }
  save_id_ = std::move(save_id);
  return {};
}

void NewGameConsent::Observe(const archipelago::Client& client, const archipelago::Event& event) {
  if (const auto* connected = std::get_if<ev::Connected>(&event)) {
    OnConnected(*connected);
    return;
  }
  // A new handshake sends its Connected right after its proposal: anything else leaves it unpaired.
  if (proposal_ && !proposal_->paired) proposal_.reset();
  if (const auto* proposed = std::get_if<ev::BindProposed>(&event)) {
    OnProposed(client, *proposed);
  } else if (const auto* bound = std::get_if<ev::SaveBound>(&event)) {
    OnBound(client, *bound);
  } else if (std::holds_alternative<ev::Disconnected>(event) ||
             std::holds_alternative<ev::Refused>(event) ||
             std::holds_alternative<ev::BindingProblem>(event)) {
    proposal_.reset();
    connection_.reset();
  }
}

void NewGameConsent::OnProposed(const archipelago::Client& client,
                                const ev::BindProposed& proposed) {
  proposal_ = Proposal{.offer = {.save_id = client.Binding().save_id,
                                 .room = {.seed = proposed.seed,
                                          .slot = proposed.slot,
                                          .slot_name = proposed.slot_name},
                                 .unbound_checks = proposed.unbound_checks,
                                 .proposal_id = proposed.proposal_id,
                                 .connection_id = 0,
                                 .generation = generation_},
                       .paired = false};
  // The save was loaded while connected: only a connection that is still the latest counts.
  if (connection_ && connection_->room == proposal_->offer.room &&
      client.IsConnected(connection_->id)) {
    proposal_->paired = true;
    proposal_->offer.connection_id = connection_->id;
  }
}

void NewGameConsent::OnConnected(const ev::Connected& connected) {
  const NewGameRoom room{
      .seed = connected.seed, .slot = connected.slot, .slot_name = connected.slot_name};
  connection_ = Connection{
      .room = room,
      .id = connected.connection_id,
      .compatible = DisplayableRoom(room.seed, room.slot, room.slot_name) &&
                    BindingAllowed(mode_ == NewGameMode::kDeliveryRig, {},
                                   SlotCompatible(connected.slot_data), room.seed, room.slot)};
  if (!proposal_) return;
  if (!proposal_->paired && proposal_->offer.room == room) {
    proposal_->paired = true;
    proposal_->offer.connection_id = connected.connection_id;
  } else {
    proposal_.reset();  // another room, or a newer connection than the paired one
  }
}

void NewGameConsent::OnBound(const archipelago::Client& client, const ev::SaveBound& bound) {
  proposal_.reset();
  if (save_id_.empty() || bound.binding.save_id != save_id_) return;
  const auto binding = client.Binding();
  const bool consented = confirmed_ && RoomOf(bound.binding) == confirmed_->room &&
                         binding.save_id == save_id_ && RoomOf(binding) == confirmed_->room;
  end_ = consented ? NewGameConsentStatus::kBound : NewGameConsentStatus::kFailed;
  confirmed_.reset();
}

std::optional<BindOffer> NewGameConsent::Offer(const archipelago::Client& client) const {
  if (!proposal_ || Status() != NewGameConsentStatus::kOffered) return std::nullopt;
  const auto binding = client.Binding();
  if (binding.save_id != save_id_ || binding.Bound() ||
      !client.IsConnected(proposal_->offer.connection_id) ||
      !client.IsProposalCurrent(proposal_->offer.proposal_id)) {
    return std::nullopt;
  }
  return proposal_->offer;
}

Result<bool> NewGameConsent::Confirm(archipelago::Client& client, const BindOffer& shown) {
  const auto current = Offer(client);
  proposal_.reset();
  if (current != shown) return Fail("the offer shown is not the current one");
  // True means only that the proposal was current; the binding shows whether it committed.
  if (!client.AnswerBind(shown.proposal_id, archipelago::BindDecision::kConfirm)) return false;

  const auto binding = client.Binding();
  if (!binding.Bound() || binding.save_id != save_id_ || RoomOf(binding) != shown.room) {
    end_ = NewGameConsentStatus::kFailed;
    return Fail("Archipelago did not bind the new character");
  }
  confirmed_ = shown;
  return true;
}

Result<void> NewGameConsent::Decline(archipelago::Client& client) {
  if (confirmed_ || end_ == NewGameConsentStatus::kBound) {
    return Fail("the new character is already bound");
  }
  if (proposal_ && proposal_->offer.save_id == client.Binding().save_id) {
    // False: the proposal was already stale, and there is nothing left to decline.
    std::ignore =
        client.AnswerBind(proposal_->offer.proposal_id, archipelago::BindDecision::kDecline);
  }
  proposal_.reset();
  if (!save_id_.empty()) end_ = NewGameConsentStatus::kDeclined;
  return {};
}

void NewGameConsent::Retry() {
  if (confirmed_ || end_ == NewGameConsentStatus::kBound) return;
  ++generation_;
  end_ = NewGameConsentStatus::kIdle;
  proposal_.reset();
  connection_.reset();
}

NewGameConsentStatus NewGameConsent::Status() const {
  if (save_id_.empty()) return NewGameConsentStatus::kIdle;
  if (end_ != NewGameConsentStatus::kIdle) return end_;
  if (confirmed_) return NewGameConsentStatus::kConfirming;
  if (!proposal_ || !proposal_->paired || proposal_->offer.save_id != save_id_ || !connection_ ||
      connection_->id != proposal_->offer.connection_id) {
    return NewGameConsentStatus::kWaiting;
  }
  return connection_->compatible ? NewGameConsentStatus::kOffered
                                 : NewGameConsentStatus::kIncompatible;
}

}  // namespace cvap::ap
