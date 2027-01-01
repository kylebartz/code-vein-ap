// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// code-vein-ap: the client mod. A DLL exporting the hot-reload contract (gml_mod_init and
// gml_mod_shutdown), so whatever loads it may also unload and reload it while the game runs.
// This file only wires the layers together (docs/ARCHITECTURE.md).
#include <windows.h>

#include <expected>

#include "gml/mod.h"

#include "ap/connection_panel.h"
#include "ap/save_binding.h"
#include "base/entry.h"
#include "base/error.h"
#include "build/build.h"
#include "cv/arena_gate.h"
#include "cv/connection_panel.h"
#include "cv/cv.h"
#include "cv/save.h"
#include "cv/shops.h"
#include "cv/title.h"
#ifdef CVAP_DEV
#include "dev/commands.h"
#include "dev/diagnostics.h"
#include "dev/journal.h"
#include "ue/text_read.h"
#endif
#include "ue/game_thread.h"
#include "ue/label.h"
#include "ue/ue.h"

namespace cvap {

// The engine's entry points, then the game thread on them, then (dev) the diagnostics, the
// commands and the journal of the game layer's events. On the first load the engine may not have
// started yet; a reload later checks the entry points against the live engine.
static void OnTick(ue::GameThread game_thread) {
  cv::OnEveryTick(game_thread);
  ap::OnTick(game_thread);
  cv::OnConnectionPanelTick(game_thread);
}

static Result<void> Start(const gml::mod::Host& host) {
  host.Info("code-vein-ap " CVAP_VERSION " loaded (generation {}, pid {})", host.Generation(),
            GetCurrentProcessId());

  // Label rows require the texture pak; without it the mod does not start.
  if (const auto pak = build::FindPickupTexturePak(); !pak) return std::unexpected(pak.error());
  const Result<build::Engine> engine = build::FindEngine(host);
  if (!engine) return std::unexpected(engine.error());  // nothing else can work
  if (const Result<bool> checked = build::CheckEngine(host, *engine); !checked) {
    host.Error("{}", checked.error().message);  // the mod carries on: it may still work
  }

  ue::SetGlobals({.gnames = engine->gnames,
                  .guobjectarray = engine->guobjectarray,
                  .process_event_slot = engine->process_event_slot,
                  .find_implementation = &build::FindImplementation});
  if (const auto labels = build::CheckLabelMethods(host); labels) {
    ue::SetLabelMethodFinder(&build::FindLabelMethod);
  } else {
    host.Error("{}", labels.error().message);
  }
#ifdef CVAP_DEV
  // Settings drafts: checked apart from the labels, so a failure here leaves pickup labels working.
  // The mod's editor natives still never read (cv/settings_editor.h, DraftReads::kOff).
  if (const auto drafts = build::CheckDraftMethods(host); drafts) {
    ue::SetTextReadFinder(&build::FindDraftMethod);
  } else {
    host.Error("{}", drafts.error().message);
  }
#endif
  const auto trade_item_row = build::FindTradeItemRow(host);
  if (trade_item_row) {
    cv::SetTradeItemRowFinder(*trade_item_row);
  } else {
    host.Error("{}", trade_item_row.error().message);
  }
  entry::Run("starting character binding", [&]() -> Result<void> {
    const auto saves = build::FindSaveDirectory();
    if (!saves) return std::unexpected(saves.error());
    const auto slot = build::FindCharacterSlot(host);
    if (!slot) return slot;
    const auto started = ap::Start(*saves);
    if (!started) return started;
    const auto task = build::FindCharacterSaveTask(host);
    if (!task) host.Error("{}", task.error().message);
    cv::ConfigureSave(&build::ReadCharacterSlot, &ap::BeforeSave,
                      task ? &build::CharacterSaveActive : nullptr);
    return {};
  });
  if (ap::Configured()) {
    entry::Run("finding the optional Seal warning hook", [&]() -> Result<void> {
      const auto hit = build::FindReceiveHit(host);
      if (!hit) return std::unexpected(hit.error());
      cv::SetReceiveHit(*hit);
      return {};
    });
  }
  // A configured room asks for Offline before the choice (#117): Online play gives no checks.
  cv::SetTitleLabel(ap::Configured() ? u"Archipelago " CVAP_VERSION u" \u00B7 Choose Offline"
                                     : u"Archipelago " CVAP_VERSION u" \u00B7 Mod loaded");
#ifdef CVAP_DEV
  cv::SetPreviewReader(&ap::ReadStatsPreview);
#endif
  ue::StartGameThread(host, engine->engine_tick_slot, &cv::OnFirstTick, &OnTick);

#ifdef CVAP_DEV
  dev::StartDiagnostics(host);
  dev::StartCommands(host);
  dev::StartJournal();
#endif
  return {};
}

// Stops the threads and fails queued work. The host removes the hooks after this returns.
static void Stop() {
#ifdef CVAP_DEV
  dev::StopJournal();
  dev::StopDiagnostics();
  cv::RemoveConnectionPanel();
#endif
  cv::RemoveTitleLabel();  // needs the game thread
  ap::FinishChecks();      // so does this
  ue::StopGameThread();    // then this: it waits for cv/'s tick functions, which may install hooks
  cv::Stop();
  ap::Stop();
}

// The mod stays loaded when starting fails, so that a reload can try again.
static bool OnInit(gml::mod::Host& host) noexcept {
  entry::Run("init", [&] { return Start(host); });
  return true;
}

static void OnShutdown() noexcept {
  entry::Run("shutdown", [] { Stop(); });
}

}  // namespace cvap

GML_MOD(cvap::OnInit, cvap::OnShutdown)
