// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/collected_triggers.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <mutex>
#include <span>
#include <string>
#include <utility>

#include "ap/generated.h"
#include "ap/runtime.h"
#include "base/entry.h"
#include "base/error.h"
#include "cv/flow.h"
#include "cv/save.h"
#include "ue/game_thread.h"

namespace cvap::ap::runtime {

namespace {

// How long a deferred attempt waits before it looks again for the placements' level, an unused
// trigger, a quiet field or the attached slot: about half a second at 60 frames, as the Oliver
// gate's. The tick reads the collected set as often: each read locks the client, which its network
// thread also holds.
constexpr uint32_t kCollectedRetryTicks = 30;

// Only ground items are hidden. Leave the chests openable: a real opening sets the hold while the
// award guard withholds the contents (research/chests.md, "The guard"). generated.cc checks that
// the catalog's ground items fit cv::kMaxCollectedPlacements.

// What an attempt did: the triggers set as asked, set but due again, or nothing yet.
enum class Attempt : uint8_t { kDone, kRetry, kDeferred };

// One attempt for `wanted`.
[[nodiscard]] Result<Attempt> ApplyCollected(ue::GameThread game_thread, Saves& state,
                                             GroundSet wanted) {
  bool stale = false;
  if (wanted != 0) {
    // Hiding waits for a quiet Offline field, as the mod's other effects; showing never waits.
    if (!cv::RequireOfflineField(game_thread)) return Attempt::kDeferred;
    const Result<int32_t> slot = cv::CharacterSlot(game_thread);
    if (!slot) return std::unexpected(slot.error());
    // Another character's slot: nothing is hidden for it, what was is shown, and the attempt is
    // due again, so a mismatch that passes hides the attached character's set after all.
    stale = *slot != *state.slot;
    if (stale) wanted = 0;
  }

  std::array<cv::CollectedPlacement, cv::kMaxCollectedPlacements> placements;
  std::size_t count = 0;
  for (const Ground placement : GroundPlacements()) {
    if ((wanted & Bit(placement)) == 0) continue;
    const auto [level, actor] = GroundActorOf(placement);
    placements.at(count++) = {.level = level, .actor = actor};
  }
  const Result<cv::CollectedTriggers> result =
      cv::SetCollectedTriggers(game_thread, std::span(placements).first(count));
  if (!result) return std::unexpected(result.error());
  return stale || *result == cv::CollectedTriggers::kRetry ? Attempt::kRetry : Attempt::kDone;
}

// A new set, or an attempt that set the triggers: a failure from now on gets its own retry and log.
void ForgetFailure(Saves& state) {
  state.collected_failure_retried = false;
  state.collected_error.clear();
}

}  // namespace

GroundSet CollectedElsewhere(const Saves& state) {
  if (!state.connection || !state.client || !state.slot || !state.attached_pickup ||
      !state.binding_active || !state.pickup_eligible) {
    return 0;
  }
  GroundSet collected = 0;
  for (const Ground placement : GroundPlacements()) {
    const auto location = PickupLocation(state, placement);
    // The Coin is a check only where the room's setting enables it.
    if (!location || (placement == Ground::kCoin && state.extra_pickups != true)) continue;
    // This character's own take, while its evidence is kept: no walk for it. Once
    // reported the bit is gone, and the trigger's own state (taken) leaves it alone.
    if ((state.attached_pickup->Read() & Bit(placement)) != 0) continue;
    if (state.client->Collected(*location)) collected |= Bit(placement);
  }
  return collected;
}

void QueueCollectedTriggers(Saves& state) {
  const bool new_field = !std::exchange(state.collected_in_field, true);
  if (new_field || state.collected_poll_ticks == 0) {
    state.collected_poll_ticks = kCollectedRetryTicks;
    const GroundSet wanted = CollectedElsewhere(state);
    // A field with nothing collected and nothing held asks nothing of the game.
    if (wanted != state.collected_seen ||
        (new_field && (wanted != 0 || cv::CollectedTriggersHeld()))) {
      state.collected_due = true;
      state.collected_wait_ticks = 0;
      ForgetFailure(state);
    }
  } else {
    --state.collected_poll_ticks;
  }
  if (!state.collected_due || state.collected_queued) return;
  if (state.collected_wait_ticks > 0) {
    --state.collected_wait_ticks;
    return;
  }
  state.collected_queued =
      ue::QueueOnGameThread("Archipelago collected triggers", &CollectedTriggersOnGameThread)
          .has_value();
}

ue::Step CollectedTriggersOnGameThread(ue::GameThread game_thread) {
  Saves& state = State();
  const std::scoped_lock lock(state.mutex);
  state.collected_queued = false;
  entry::Run("hiding collected triggers", [&]() -> Result<void> {
    // A change this job is the first to see is a new set, as one the tick's poll sees.
    const GroundSet wanted = CollectedElsewhere(state);
    if (std::exchange(state.collected_seen, wanted) != wanted) ForgetFailure(state);
    const Result<Attempt> attempt = ApplyCollected(game_thread, state, wanted);
    if (attempt) {
      state.collected_due = *attempt != Attempt::kDone;
      // A deferral set nothing: a failure before it keeps its retry used and its log.
      if (*attempt != Attempt::kDeferred) ForgetFailure(state);
    } else {
      // A failure may have left work behind (a trigger kept hidden, one busy): one more attempt
      // after the wait, then none until a set attempt, a change or a new field.
      state.collected_due = !std::exchange(state.collected_failure_retried, true);
    }
    state.collected_wait_ticks = state.collected_due ? kCollectedRetryTicks : 0;
    if (attempt) return {};
    // Logged once while it repeats.
    if (std::exchange(state.collected_error, attempt.error().message) == attempt.error().message) {
      return {};
    }
    return std::unexpected(attempt.error());
  });
  return ue::Step::kDone;
}

}  // namespace cvap::ap::runtime
