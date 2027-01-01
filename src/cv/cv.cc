// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/cv.h"

#include <array>
#include <optional>
#include <span>
#include <variant>

#include "gml/mod.h"

#include "base/entry.h"
#include "base/error.h"
#include "base/timing.h"
#include "cv/display_item.h"
#include "cv/events.h"
#include "cv/flow.h"
#ifdef CVAP_DEV
#include "cv/button_events.h"
#include "cv/inventory_cursor.h"
#endif
#include "cv/modules.h"
#include "cv/pickup_texture.h"
#include "cv/save.h"
#include "cv/ui.h"
#include "ue/declare.h"
#include "ue/game_thread.h"

namespace cvap::cv {

std::span<ue::Declarations* const> Declarations() {
  static const std::array kGroups = {
      &BossDeclarations(),
      &ChestDeclarations(),
      &ChestInputDeclarations(),
      &DeathDeclarations(),
      &FlowDeclarations(),
      &OnlineDeclarations(),
      &SessionDeclarations(),
      &InstanceDeclarations(),
      &SingletonDeclarations(),
      &HudDeclarations(),
      &InventoryDeclarations(),
      &GrantDeclarations(),
      &NameDeclarations(),
      &ItemDeclarations(),
      &PickupDeclarations(),
      &PartnerDeclarations(),
      &PlayerDeclarations(),
      &ProgressDeclarations(),
      &RestorationDeclarations(),
      &ShopDeclarations(),
      &TitleDeclarations(),
      &WorldDeclarations(),
      &BossTriggerDeclarations(),
      &ArenaContactDeclarations(),
      &ArenaGateDeclarations(),
      &CollectedTriggerDeclarations(),
      &DisplayItemDeclarations(),
      &PickupTextureDeclarations(),
#ifdef CVAP_DEV
      &InventoryCursorDeclarations(),
      &PointerDeclarations(),
      &Ui().mouse_group,
      &Ui().panel_group,
      &Ui().slot_group,
      &Ui().settings_group,
      &Ui().actions_group,
      &SettingsEditorDeclarations(),
      &SettingsDummyTrialDeclarations(),
      &ProgressCommandDeclarations(),
      &CheckPointDeclarations(),
      &PositioningDeclarations(),
      &TitleProbeDeclarations(),
      &TitleProbeDispatchDeclarations(),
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
  RemovePriorConnectionPanel(game_thread);
#ifdef CVAP_DEV
  RestoreInventoryCursor(game_thread);
#endif
  Result<void> installed;
  if (DeathDeclarations().Ready()) installed = InstallDeathHooks(host);  // else logged above
  if (installed && ProgressDeclarations().Ready() && FlowDeclarations().Ready()) {
    installed = InstallProgressHooks(host);
  }
  if (installed && ProgressDeclarations().Ready()) installed = ScheduleSaveHooks();
  if (installed && ItemDeclarations().Ready()) installed = InstallItemHooks(host);
  if (installed && PickupDeclarations().Ready()) {
    if (!InstanceDeclarations().Ready() || !FlowDeclarations().Ready() ||
        !ItemDeclarations().Ready()) {
      installed = Fail("pickups require the game instance, flow and item declarations");
    } else {
      installed = InstallPickupHooks(host);
    }
  }
  if (installed && ChestDeclarations().Ready()) installed = InstallChestHooks(host);
  // The replaced chest's award needs its opening and its contents' release (research/chests.md).
  if (installed && ChestDeclarations().Ready() && PickupDeclarations().Ready() &&
      GrantDeclarations().Ready()) {
    installed = InstallAwardGuard(host);
    // A missing or shared input body leaves every chest vanilla, not half replaced; the other
    // modules' hooks still go on, so it is logged here rather than failing the first tick.
    if (installed && ChestInputDeclarations().Ready()) {
      if (const auto input = InstallChestInputHook(host); !input) {
        host.Error("chests: no input hook, so no chest is refused or replaced: {}",
                   input.error().message);
      }
    }
  }
  if (installed && BossDeclarations().Ready()) installed = InstallBossHooks(host);
  if (installed && RestorationDeclarations().Ready() && ItemDeclarations().Ready()) {
    installed = InstallRestorationHooks(host);
  }
  if (installed && ShopDeclarations().Ready()) installed = InstallShopHooks(host);
  if (installed) installed = InstallPartnerHooks(host);
  entry::Run("installing the optional Seal warning hook",
             [&] { return InstallArenaContactHook(host); });
  host.Info("first tick: {} objects; types {}, members {}, hooks {}", resolved.objects,
            timing::Describe(resolved.types), timing::Describe(resolved.members),
            timing::Describe(timing::Clock::now() - start));
  return installed;
}

static void WatchProgress(ue::GameThread game_thread) {
  if (!FlowDeclarations().Ready()) return;  // logged at first
  const std::optional<FlowChange> change = WatchFlow(game_thread);
  if (change && change->event) {
    std::visit(
        [&](const auto& event) { Emit(game_thread, {.tick = ue::TickCount(), .data = event}); },
        *change->event);
  }
  if (ProgressDeclarations().Ready()) OnProgressTick(game_thread, change);
}

void OnEveryTick(ue::GameThread game_thread) {
  OnBossTick(game_thread);
  OnArenaGateTick(game_thread);
  OnItemTick(game_thread);
  OnRestorationTick(game_thread);
  WatchProgress(game_thread);
  OnTitleTick(game_thread);  // after the flow is read
#ifdef CVAP_DEV
  OnTitleProbeTick(game_thread);  // so is this, and only while armed
#endif
  OnPickupTick(game_thread);
  OnChestTick(game_thread);
  OnShopTick(game_thread);
}

void Stop() {
  ForgetSaveHooks();
  ForgetArenaContactHook();
  ForgetBossHooks();
  ForgetChestHooks();
  ForgetAwardGuard();
  ForgetDeathHooks();
  ForgetItemHooks();
  ForgetPickupHooks();
  ForgetProgressHooks();
  ForgetRestorationHooks();
  ForgetShopHooks();
#ifdef CVAP_DEV
  ForgetSyntheticRefusal();
  StopButtonEvents();
  StopTitleProbe();
#endif
  ForgetPartnerHooks();
}

}  // namespace cvap::cv
