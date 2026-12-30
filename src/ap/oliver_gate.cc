// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include <cstdint>
#include <expected>
#include <mutex>
#include <string_view>
#include <utility>

#include "ap/generated.h"
#include "ap/runtime.h"
#include "base/entry.h"
#include "base/error.h"
#include "cv/arena_gate.h"
#include "cv/flow.h"
#include "cv/grants.h"
#include "ue/game_thread.h"

namespace cvap::ap::runtime {

namespace {

// Oliver's arena: BP_BossArea_St02 in St02_Underpass_Enemy (cv/approach.cc's Oliver anchor), its
// BossDefeatSymbol the Oliver location's game key (generated.cc).
constexpr cv::ArenaGateRule kOliverArena{
    .package = "/Game/Environment/St02_Underpass/Maps/St02_Underpass_Enemy",
    .defeat_symbol = "Boss_St02"};

// How long a deferred gate waits before it looks again for a quiet field, or for the arena's
// level and an empty trigger: about half a second at 60 frames, as the partner check. A new field,
// connection, character or Seal is tried at the next tick.
constexpr uint32_t kGateRetryTicks = 30;

// Only on a denied attempt with a known missing Seal (research/bosses.md, E).
constexpr std::u16string_view kSealMissingNotice =
    u"Oliver's arena is closed until you receive Seal: Oliver Collins.";

// One step of the gate for `entry`; whether it is still due.
Result<bool> ApplyGate(ue::GameThread game_thread, OliverEntry entry) {
  if (entry == OliverEntry::kOpen) {
    if (!cv::ArenaGateHeld()) return false;
    const Result<cv::ArenaGate> opened = cv::SetArenaGate(game_thread, kOliverArena, false);
    if (!opened) return std::unexpected(opened.error());
    return false;
  }

  // Closing waits for a quiet Offline field and the grant's safe point, as any of the mod's
  // effects; an attachment isn't needed, as an unknown entry closes too.
  if (!cv::RequireOfflineField(game_thread) || !cv::GrantReady(game_thread)) return true;
  const Result<cv::ArenaGate> gate = cv::SetArenaGate(game_thread, kOliverArena, true);
  if (!gate) return std::unexpected(gate.error());
  switch (*gate) {
    case cv::ArenaGate::kClosed:
      return false;
    case cv::ArenaGate::kNotLoaded:
    case cv::ArenaGate::kOccupied:
      return true;  // the level streams in, or the player steps out of the trigger
    case cv::ArenaGate::kOpen:
    case cv::ArenaGate::kNoLevel:
    case cv::ArenaGate::kAbsent:
    case cv::ArenaGate::kInFight:
      return false;  // nothing to gate in this field
  }
  return false;
}

// The entry for the gate: the policy's, but unknown while the native slot isn't the attached
// save's, as the receipt read is another character's then.
OliverEntry GateEntry(ue::GameThread game_thread, Saves& state) {
  const OliverEntry entry = OliverEntryOf(state);
  if (entry == OliverEntry::kOpen && state.slot && state.attached_pickup != nullptr &&
      !RequireAttachedSlotForEvidence(game_thread, *state.slot)) {
    return OliverEntry::kUnknown;
  }
  return entry;
}

}  // namespace

void QueueOliverGate(Saves& state) {
  if (!std::exchange(state.gate_in_field, true)) {
    state.gate_due = true;
    state.gate_wait_ticks = 0;
  }
  if (state.gate_queued || (!state.gate_due && !cv::ArenaDenialPending())) return;
  if (state.gate_wait_ticks > 0) {
    --state.gate_wait_ticks;
    return;
  }
  state.gate_queued =
      ue::QueueOnGameThread("Archipelago Oliver gate", &OliverGateOnGameThread).has_value();
}

ue::Step OliverGateOnGameThread(ue::GameThread game_thread) {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  state.gate_queued = false;
  entry::Run("gating Oliver's arena", [&]() -> Result<void> {
    // A policy or character change cancels the old attempt's UI. Always handle
    // delivery first, even if this job was originally queued by a collision.
    if (!state.gate_due) {
      if (!state.gate_in_field || !state.slot ||
          GateEntry(game_thread, state) != OliverEntry::kSealMissing ||
          !RequireAttachedField(game_thread, *state.slot) || !cv::GrantReady(game_thread)) {
        cv::DropArenaDenial(game_thread);
        return {};
      }
      const auto denied = cv::TakeArenaDenial(game_thread);
      if (!denied) return std::unexpected(denied.error());
      if (!*denied) return {};
      return cv::ShowFieldNotice(game_thread, kSealMissingNotice);
    }
    cv::DropArenaDenial(game_thread);
    const Result<bool> due = ApplyGate(game_thread, GateEntry(game_thread, state));
    state.gate_due = due.value_or(false);  // a failure is logged once; the next change tries again
    state.gate_wait_ticks = state.gate_due ? kGateRetryTicks : 0;
    if (!due) return std::unexpected(due.error());
    return {};
  });
  return ue::Step::kDone;
}

}  // namespace cvap::ap::runtime
