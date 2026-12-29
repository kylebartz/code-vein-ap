// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_SAVE_BINDING_H_
#define SRC_AP_INCLUDE_AP_SAVE_BINDING_H_

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>

#include "gml/archipelago/client.h"

#include "ap/generated.h"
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
// The current Offline character has an attached, verified binding and can report checks.
[[nodiscard]] bool CharacterReady(ue::GameThread game_thread);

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
