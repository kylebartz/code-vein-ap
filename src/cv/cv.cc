// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/cv.h"

#include <array>
#include <span>
#include <vector>

#include "gml/mod.h"

#include "base/error.h"
#include "cv/modules.h"
#include "ue/declare.h"
#include "ue/game_thread.h"

namespace cvap::cv {

std::span<ue::Declarations* const> Declarations() {
  static const std::array kGroups = {&InstanceDeclarations(), &PlayerDeclarations(),
                                     &ProgressDeclarations()};
  return kGroups;
}

Result<void> OnFirstTick(ue::GameThread game_thread) {
  const gml::mod::Host& host = gml::mod::CurrentHost();
  // Each failure is its own line, as the declarations are listed: Resolve's report, not this
  // function's failure.
  const std::vector<Error> errors = ue::Resolve(game_thread, Declarations());
  for (const Error& error : errors) host.Error("declaration {}", error.message);
  host.Info("declarations: {} groups resolved, {} declaration error(s)", Declarations().size(),
            errors.size());

  if (!PlayerDeclarations().Ready()) return {};  // logged above; its hook needs them
  return InstallPlayerHooks(host);
}

void Stop() { ForgetPlayerHooks(); }

}  // namespace cvap::cv
