// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_SAVE_BINDING_H_
#define SRC_AP_INCLUDE_AP_SAVE_BINDING_H_

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include "gml/archipelago/client.h"

#include "ap/generated.h"
#include "ap/new_game.h"
#include "base/error.h"
#include "cv/save.h"
#include "ue/game_thread.h"

namespace cvap::ap {

[[nodiscard]] Result<void> Start(const std::filesystem::path& saves);
// Whether Start found a room configured (archipelago.cfg beside the saves); false before it.
[[nodiscard]] bool Configured();
// Before the game thread stops (OnShutdown): on it, reports the attached character's pending
// check if the session reads quiet now (2 s at most). Otherwise, or without a game thread, the
// evidence stays in the host for the character's next attachment.
void FinishChecks();
// Off the game thread, which can't read the session: reports no check.
void Stop();
void OnTick(ue::GameThread game_thread);
// The current Offline character has an attached, verified binding but may still need consent.
[[nodiscard]] bool CharacterReady(ue::GameThread game_thread);

// Capture when opening the form. Loading even the same character expires its drafts.
struct BindOwner {
  std::string save_id;
  uint64_t generation = 0;
  bool operator==(const BindOwner&) const = default;
};
[[nodiscard]] std::optional<BindOwner> CurrentBindOwner(ue::GameThread game_thread);

// One explicit connection request of one character, for its waiting UI.
struct BindRequest {
  std::string save_id;
  uint64_t sequence = 0;
  bool operator==(const BindRequest&) const = default;
};
// A stale form changes nothing. A submission by the current owner retires the previous
// request even if validation or queuing fails.
[[nodiscard]] Result<BindRequest> RequestUnboundConnection(ue::GameThread game_thread,
                                                           const BindOwner& shown,
                                                           std::string server,
                                                           std::string slot_name,
                                                           std::string password);
// Back while waiting ends this connection. Once offered, use DeclineBindOffer instead.
[[nodiscard]] Result<void> CancelBindRequest(ue::GameThread game_thread,
                                             const BindRequest& request);

// The offer to show now, rechecked against the connection, the character and owned checks.
// A waiting form must use its own request so a newer submission cannot answer the old form.
[[nodiscard]] std::optional<BindOffer> PendingBindOffer(ue::GameThread game_thread);
[[nodiscard]] std::optional<BindOffer> PendingBindOffer(ue::GameThread game_thread,
                                                        const BindRequest& request);
// Yes binds through WithBinding. No leaves the character unbound and disconnects.
// Both answers require the exact offer still shown.
[[nodiscard]] Result<void> ConfirmBindOffer(ue::GameThread game_thread, const BindOffer& shown);
[[nodiscard]] Result<void> DeclineBindOffer(ue::GameThread game_thread, const BindOffer& shown);

// Whether the current character may enter Oliver's arena (ap/generated.h, OliverEntry). Policy
// only: nothing enforces it yet (#119).
[[nodiscard]] OliverEntry OliverEntryFor(ue::GameThread game_thread);
[[nodiscard]] Result<cv::SavePreparation> BeforeSave(ue::GameThread game_thread,
                                                     cv::SaveRequest request);

// Apply a game effect and report it to the library in one game-thread operation. A save
// requested inside it is issued when the operation returns successfully. The caller supplies
// an upper bound on the encoded binding growth so capacity is checked before any effects.
[[nodiscard]] Result<void> WithBinding(
    ue::GameThread game_thread, std::size_t max_growth,
    const std::function<Result<void>(gml::archipelago::Client&)>& apply);

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_SAVE_BINDING_H_
