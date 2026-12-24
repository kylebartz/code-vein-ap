// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// What each module of cv/ gives cv.cc, which resolves and hooks them all: private to the layer
// (under internal/, on the include path of cv's own sources only).
#ifndef SRC_CV_INTERNAL_CV_MODULES_H_
#define SRC_CV_INTERNAL_CV_MODULES_H_

#include "gml/mod.h"

#include "base/error.h"
#include "ue/declare.h"

namespace cvap::cv {

// death.cc, instance.cc, player.cc, progress.cc: each module's declarations.
[[nodiscard]] ue::Declarations& DeathDeclarations();
[[nodiscard]] ue::Declarations& InstanceDeclarations();
[[nodiscard]] ue::Declarations& PlayerDeclarations();
[[nodiscard]] ue::Declarations& ProgressDeclarations();

// death.cc: the hook on AIDataManager::OnPlayerDeath, once its declarations resolved; and
// forgetting it in OnShutdown.
[[nodiscard]] Result<void> InstallDeathHooks(const gml::mod::Host& host);
void ForgetDeathHooks();

}  // namespace cvap::cv

#endif  // SRC_CV_INTERNAL_CV_MODULES_H_
