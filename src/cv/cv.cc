// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/cv.h"

#include <array>
#include <optional>
#include <span>
#include <variant>

#include "gml/mod.h"

#include "base/error.h"
#include "base/timing.h"
#include "cv/events.h"
#include "cv/flow.h"
#include "cv/modules.h"
#include "ue/declare.h"
#include "ue/game_thread.h"

namespace cvap::cv {

std::span<ue::Declarations* const> Declarations() {
  static const std::array kGroups = {
      &DeathDeclarations(),           &FlowDeclarations(),
      &InstanceDeclarations(),        &ItemDeclarations(),
      &PickupDeclarations(),          &PlayerDeclarations(),
      &ProgressDeclarations(),
#ifdef CVAP_DEV
      &ProgressCommandDeclarations(), &GrantDeclarations(),
      &CheckPointDeclarations(),      &OnlineDeclarations(),
      &WorldDeclarations(),
#endif
  };
  return kGroups;
}

Result<void> OnFirstTick(ue::GameThread game_thread) {
  const gml::mod::Host& host = gml::mod::CurrentHost();
  // Each failure is its own line, as the declarations are listed: Resolve's report, not this
  // function's failure.
  const ue::Resolution resolved = ue::Resolve(game_thread, Declarations());
  for (const Error& error : resolved.errors) host.Error("declaration {}", error.message);
  host.Info("declarations: {} groups resolved, {} declaration error(s)", Declarations().size(),
            resolved.errors.size());

  // The parts of the first tick, for its budget (docs/standards/performance.md).
  const timing::Clock::time_point start = timing::Clock::now();
  Result<void> installed;
  if (DeathDeclarations().Ready()) installed = InstallDeathHooks(host);  // else logged above
  if (installed && ProgressDeclarations().Ready() && FlowDeclarations().Ready()) {
    installed = InstallProgressHooks(host);
  }
  if (installed && ItemDeclarations().Ready()) installed = InstallItemHooks(host);
  host.Info("first tick: {} objects; types {}, members {}, hooks {}", resolved.objects,
            timing::Describe(resolved.types), timing::Describe(resolved.members),
            timing::Describe(timing::Clock::now() - start));
  return installed;
}

void OnEveryTick(ue::GameThread game_thread) {
  if (!ProgressDeclarations().Ready() || !FlowDeclarations().Ready()) return;  // logged at first
  const std::optional<FlowChange> change = WatchFlow(game_thread);
  if (change && change->event) {
    std::visit(
        [&](const auto& event) { Emit(game_thread, {.tick = ue::TickCount(), .data = event}); },
        *change->event);
  }
  OnProgressTick(game_thread, change);
}

void Stop() {
  ForgetDeathHooks();
  ForgetItemHooks();
  ForgetProgressHooks();
}

}  // namespace cvap::cv
