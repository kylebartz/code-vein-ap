// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// New Game's first binding (#99): a new character is created and saved natively first, unbound,
// and binds to a room only with the player's explicit consent to the exact proposal shown. Until
// then the runtime refuses new check placements and the library keeps earlier unbound checks
// separate (archipelago/SPEC.md, "Binding a save"). The same consent applies after loading an
// unbound character. Drop it with the client, including on a hot reload.
#ifndef SRC_AP_INCLUDE_AP_NEW_GAME_H_
#define SRC_AP_INCLUDE_AP_NEW_GAME_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "gml/archipelago/client.h"

#include "base/error.h"

namespace cvap::ap {

// The room a proposal binds to.
struct NewGameRoom {
  std::string seed;
  int slot = -1;
  std::string slot_name;

  bool operator==(const NewGameRoom&) const = default;
};

// What the consent prompt shows, exactly as Confirm takes it back. The connection ID and the
// generation make an offer from another connection, client or Track never current.
struct BindOffer {
  std::string save_id;
  NewGameRoom room;
  std::size_t unbound_checks = 0;  // the character's checks so far, which would go to the room
  uint64_t proposal_id = 0;
  uint64_t connection_id = 0;
  uint64_t generation = 0;

  bool operator==(const BindOffer&) const = default;
};

// Which rooms a consent can offer, fixed when it is made: the room kinds BindingAllowed keeps
// apart, so neither kind of check is reported to the other kind of room.
enum class NewGameMode : uint8_t {
  kGenerated,    // a generated room with compatible slot data; never the delivery rig
  kDeliveryRig,  // only the #19 delivery rig's Vein slot (checks = delivery-rig)
};

enum class NewGameConsentStatus : uint8_t {
  kIdle,          // no character tracked
  kWaiting,       // tracked, no proposal paired with a live connection
  kIncompatible,  // the paired room is not one this consent's mode can offer
  kOffered,       // a compatible proposal to show
  kConfirming,    // confirmed and committed; waiting for its SaveBound
  kDeclined,      // cancelled; nothing is offered, even on a later proposal, until Retry
  kFailed,        // the binding did not commit, or bound without this consent; Retry to try again
  kBound,         // the tracked character bound to the confirmed room
};

// Consent for one new character's first binding, after native creation and its first normal save.
//
// The caller (the runtime):
// - keeps one per client in ordinary memory, and drops it on reload (connection IDs start again
//   with a reloaded library) and when the client is replaced;
// - passes every event of its one Poll here, in Poll order; this never polls or connects, and the
//   events stay the caller's;
// - dismisses a shown offer and calls Decline before any connection change it requests, whether
//   or not the request was queued (a failed RequestConnect keeps the old connection), and calls
//   Retry after a queued one;
// - makes it in the mode its configuration names, and a new one when that changes;
// - keeps its own guards: BindingAllowed with the character's owned checks before showing an
//   offer and again before confirming it, Confirm as the body of WithBinding so the binding is
//   published in the save, and declining the library's proposal when this offers none.
class NewGameConsent {
 public:
  NewGameConsent() = default;  // generated rooms
  explicit NewGameConsent(NewGameMode mode) : mode_(mode) {}

  // The new character, once its first normal save was read back: its save ID must be the loaded
  // binding's and unbound. Any earlier character and answer are forgotten, and earlier offers are
  // no longer current. A connection seen earlier counts only while it is still the latest.
  [[nodiscard]] Result<void> Track(const gml::archipelago::Client& client, std::string save_id);

  // A BindProposed pairs with the connection it was made on: the next event, when that is the
  // Connected of its room (a new handshake), or else the Connected already seen, when its room
  // matches and it is still the latest connection (the save was loaded while connected). Nothing
  // else pairs: an unpaired proposal is dropped and never offered, and only a later handshake's
  // proposal can be. Disconnected, Refused, BindingProblem, a newer proposal or another room's
  // Connected ends the proposal.
  void Observe(const gml::archipelago::Client& client, const gml::archipelago::Event& event);

  // The offer to show, checked now: the tracked save is loaded and unbound, the proposal was made
  // for it, the paired room is one this mode offers (BindingAllowed with no owned checks: in
  // kGenerated a room that isn't the rig with compatible slot data, in kDeliveryRig only the
  // rig's seed and Vein's slot, whatever its slot data), the paired connection is the latest
  // connection request's and still up, and the library can still answer the proposal
  // (Client::IsProposalCurrent: not one observed late, after another save or the same binding
  // was loaded again). Otherwise none.
  [[nodiscard]] std::optional<BindOffer> Offer(const gml::archipelago::Client& client) const;

  // The player's explicit yes to `shown`, which must be Offer(client) now; anything else fails and
  // ends the proposal. A current answer that commits gives kConfirming and true, then kBound at
  // the matching SaveBound; one that doesn't commit gives kFailed and an error. False when the
  // library found the proposal stale (AnswerBind's false): nothing changed in the save.
  [[nodiscard]] Result<bool> Confirm(gml::archipelago::Client& client, const BindOffer& shown);

  // The player's no, or a cancel: declines the current proposal, if any. The character stays
  // unbound, and nothing is offered until Retry.
  [[nodiscard]] Result<void> Decline(gml::archipelago::Client& client);

  // After the caller queued a new connection: a proposal on it can be offered again.
  void Retry();

  // From the events alone: kOffered until an event ends the proposal, even when a newer
  // connection request already made it stale. Offer is what to show.
  [[nodiscard]] NewGameConsentStatus Status() const;

 private:
  struct Proposal {
    BindOffer offer;  // its connection_id is set once paired
    bool paired = false;
  };
  struct Connection {
    NewGameRoom room;
    uint64_t id = 0;
    bool compatible = false;
  };

  void OnProposed(const gml::archipelago::Client& client,
                  const gml::archipelago::event::BindProposed& proposed);
  void OnConnected(const gml::archipelago::event::Connected& connected);
  void OnBound(const gml::archipelago::Client& client,
               const gml::archipelago::event::SaveBound& bound);

  NewGameMode mode_ = NewGameMode::kGenerated;
  std::string save_id_;
  uint64_t generation_ = 0;
  std::optional<Proposal> proposal_;
  std::optional<Connection> connection_;
  std::optional<BindOffer> confirmed_;
  NewGameConsentStatus end_ = NewGameConsentStatus::kIdle;  // kDeclined, kFailed or kBound
};

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_NEW_GAME_H_
