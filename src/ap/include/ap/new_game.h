// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// New Game's first connection (#99): the room and slot a new character will bind to, validated
// before character creation and confirmed with the player's consent when the character's first
// identity is durable. Not wired to the title menu or the runtime yet: the pinned client cannot
// say which connection request a Connected answers, so nothing here authorizes creation from a
// pinned client's events alone (research/connection-ui.md, "Archipelago boundary").
#ifndef SRC_AP_INCLUDE_AP_NEW_GAME_H_
#define SRC_AP_INCLUDE_AP_NEW_GAME_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "gml/archipelago/client.h"

#include "ap/config.h"
#include "base/error.h"

namespace cvap::ap {

// The room a New Game request reached. Not a binding: no character holds it yet.
struct NewGameRoom {
  std::string seed;
  int slot = -1;
  std::string slot_name;

  bool operator==(const NewGameRoom&) const = default;
};

// Whether a Connected answers the current request. The pinned client can't tell: Connect()
// returns nothing when it fails to queue and leaves the old connection up, and Client doesn't
// forward Session::IsConnected(connection_id). Until it does, every Connected is kUnknown.
enum class Provenance : uint8_t { kUnknown, kCurrentRequest };

enum class NewGameStatus : uint8_t {
  kIdle,
  kValidating,
  kRefused,       // the server refused the slot or password
  kIncompatible,  // not a room of this mod version, or the delivery rig
  kUnverified,    // a room answered, but not provably this request: no consent
  kValidated,     // ready for the player's consent
  kConsented,
  kCreating,     // stock creation was allowed once
  kAdopted,      // the new character's verified save ID is known
  kBound,        // the library's SaveBound for that character and room
  kInvalidated,  // disconnected, changed or replaced: submit again
};

// One New Game request at a time, over the runtime's one client. Callers: own the client's
// Poll() exclusively while this runs (no save attached, the title's own flow), hand every event
// to Observe() in order, and keep it in ordinary memory only: drop it on hot reload, unload,
// leaving the title and replacing the client.
class NewGameValidation {
 public:
  // Starts a new request for the form's draft; the config is never read. Every earlier room,
  // consent and character is forgotten first, even when this request then fails: a loaded save
  // or a draft that can't be sent. A connection an earlier request started stays this one's to
  // Cancel, unless a save is loaded. On success returns the client's earlier events, drained
  // once, in order, for the caller to handle: none of them can validate this request.
  [[nodiscard]] Result<std::vector<gml::archipelago::Event>> Submit(
      gml::archipelago::Client& client, const Connection& draft);
  void Observe(const gml::archipelago::Event& event, Provenance provenance = Provenance::kUnknown);
  // The player accepted `shown`, which must be the validated room, on a live connection with no
  // save loaded.
  [[nodiscard]] Result<void> Consent(const gml::archipelago::Client& client,
                                     const NewGameRoom& shown);
  // Stock creation may run: once per consent, while the connection stands and no save is loaded.
  [[nodiscard]] Result<void> BeginCreation(const gml::archipelago::Client& client);
  // The character the runtime verified at the first durable identity (character.cc), once.
  [[nodiscard]] Result<void> AdoptCharacter(std::string save_id);
  // Answers the adopted character's proposal: confirmed only for the consented room. Run it as
  // the body of WithBinding, as ConfirmProposal is, so the binding reaches the save. True when
  // the library took the confirmation; SaveBound, through Observe(), is the evidence it bound.
  [[nodiscard]] Result<bool> Answer(gml::archipelago::Client& client,
                                    const gml::archipelago::event::BindProposed& proposal);
  // Back or Escape before the character exists: forgets the request and disconnects the
  // connection a request of this validation started, unless a save is loaded (then the
  // connection is that save's, and stays). Writes nothing. On failure the request is forgotten
  // anyway; close the client, as RequestDisconnect asks.
  [[nodiscard]] Result<void> Cancel(gml::archipelago::Client& client);

  [[nodiscard]] NewGameStatus Status() const { return status_; }
  // The room this request validated, for the consent prompt; empty unless the status is
  // validated or later, so never a refused, unverified or invalidated room.
  [[nodiscard]] std::optional<NewGameRoom> Room() const;

 private:
  void Invalidate();
  void Forget();
  void OnConnected(const gml::archipelago::event::Connected& connected, Provenance provenance);

  NewGameStatus status_ = NewGameStatus::kIdle;
  NewGameRoom room_;
  uint64_t connection_id_ = 0;
  std::string save_id_;
  // The client's latest queued connection request is this validation's.
  bool owns_connection_ = false;
};

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_NEW_GAME_H_
