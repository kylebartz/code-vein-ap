// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// What each module of cv/ gives cv.cc, which resolves and hooks them all: private to the layer
// (under internal/, on the include path of cv's own sources only).
#ifndef SRC_CV_INTERNAL_CV_MODULES_H_
#define SRC_CV_INTERNAL_CV_MODULES_H_

#include <optional>

#include "gml/mod.h"

#include "base/error.h"
#include "cv/flow.h"
#include "ue/declare.h"

namespace cvap::cv {

// death.cc, flow.cc, instance.cc, items.cc, pickups.cc, player.cc, progress.cc: each module's
// declarations.
[[nodiscard]] ue::Declarations& DeathDeclarations();
[[nodiscard]] ue::Declarations& FlowDeclarations();
[[nodiscard]] ue::Declarations& InstanceDeclarations();
[[nodiscard]] ue::Declarations& ItemDeclarations();
[[nodiscard]] ue::Declarations& PickupDeclarations();
[[nodiscard]] ue::Declarations& PlayerDeclarations();
[[nodiscard]] ue::Declarations& ProgressDeclarations();
#ifdef CVAP_DEV
[[nodiscard]] ue::Declarations& ProgressCommandDeclarations();
[[nodiscard]] ue::Declarations& GrantDeclarations();
[[nodiscard]] ue::Declarations& CheckPointDeclarations();
[[nodiscard]] ue::Declarations& OnlineDeclarations();
[[nodiscard]] ue::Declarations& WorldDeclarations();
#endif

// Finds the actor's component by its native class. An empty result value means there is none.
[[nodiscard]] Result<ue::Object> FindComponent(ue::GameThread game_thread, ue::Object actor,
                                               ue::Class component);

// death.cc: the hook on AIDataManager::OnPlayerDeath, once its declarations resolved; and
// forgetting it in OnShutdown.
[[nodiscard]] Result<void> InstallDeathHooks(const gml::mod::Host& host);
void ForgetDeathHooks();

// items.cc: the hook on ItemComponent::RPCServer_GainItem's implementation, once its declarations
// resolved; and forgetting it in OnShutdown.
[[nodiscard]] Result<void> InstallItemHooks(const gml::mod::Host& host);
void ForgetItemHooks();

// progress.cc: the hooks on AppSaveManager's SetGameProgress and SetGameProgressInt, once its
// declarations resolved, and forgetting them; and the flag journal's part of each tick, after
// WatchFlow: acts on the flow's change, if any, and queues the journal's jobs.
[[nodiscard]] Result<void> InstallProgressHooks(const gml::mod::Host& host);
void ForgetProgressHooks();
void OnProgressTick(ue::GameThread game_thread, const std::optional<FlowChange>& change);

}  // namespace cvap::cv

#endif  // SRC_CV_INTERNAL_CV_MODULES_H_
