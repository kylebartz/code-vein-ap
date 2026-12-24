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

// instance.cc, player.cc, progress.cc: each module's declarations.
[[nodiscard]] ue::Declarations& InstanceDeclarations();
[[nodiscard]] ue::Declarations& PlayerDeclarations();
[[nodiscard]] ue::Declarations& ProgressDeclarations();

// player.cc: the hook on CharacterHelper::IsDying, once its declarations resolved; and forgetting
// it in OnShutdown.
[[nodiscard]] Result<void> InstallPlayerHooks(const gml::mod::Host& host);
void ForgetPlayerHooks();

}  // namespace cvap::cv

#endif  // SRC_CV_INTERNAL_CV_MODULES_H_
