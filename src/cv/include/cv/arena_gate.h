// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// A boss arena's entry gate (research/bosses.md, "Oliver: the Seal gate"): the arena's
// AreaActivate trigger set to block pawns, so a player can't overlap it and start the fight, and
// put back to its cooked collision profile to open. #119's window B2 measured this on Oliver's
// arena: the player stopped at the trigger with no arena event, the restore gave back the cooked
// profile and all 32 responses, and the next step forward ran the vanilla entry, intro and fight.
// Nothing else is written: no flag, position or arena field.
#ifndef SRC_CV_INCLUDE_CV_ARENA_GATE_H_
#define SRC_CV_INCLUDE_CV_ARENA_GATE_H_

#include <cstdint>
#include <string_view>

#include "base/error.h"
#include "base/memory.h"
#include "ue/game_thread.h"

namespace cvap::cv {

// The arena to gate: the package of the level it is placed in, and its BossDefeatSymbol. The
// strings have static storage.
struct ArenaGateRule {
  std::string_view package;
  std::string_view defeat_symbol;
};

enum class ArenaGate : uint8_t {
  kClosed,     // its trigger blocks pawns, as this module set it
  kOpen,       // its trigger is as cooked: never changed here, or put back
  kNoLevel,    // the world has no streaming level of that package: nothing to gate in this field
  kNotLoaded,  // the level is listed but not loaded yet: nothing read, try again
  kAbsent,     // the loaded level holds no such arena: nothing to gate in this field
  kOccupied,   // the player or the partner overlaps the trigger: nothing written, try again
  kInFight,    // the arena is active, won, or past its first phase: nothing written this field
};

// On the game thread: makes the rule's arena closed or open. Closing writes one thing,
// SetCollisionResponseToChannel(Pawn, Block) on the trigger's brush, and only when the arena is
// idle, nothing it can see overlaps the trigger, and the brush reads as cooked (its profile
// GEZ_BossWall_OverlapPawn, WorldStatic, QueryOnly, Pawn Overlap). Opening puts back only a brush
// this module closed, if it still reads as left, by SetCollisionProfileName with the profile
// name read before the block, and checks it after. Opening with nothing closed reads nothing.
// Fails, writing nothing more, if the arena, its trigger or the brush isn't what the rule
// expects, or a read back differs (a failed close is put back at once).
//
// Only the player and the partner are checked for an overlap: another pawn in the trigger (an
// enemy, a co-op player) isn't, as listing a trigger's overlaps allocates in the game.
[[nodiscard]] Result<ArenaGate> SetArenaGate(ue::GameThread game_thread, const ArenaGateRule& rule,
                                             bool closed);

// Whether this module holds an arena closed, by its record in the host's state: also one an
// earlier load of the DLL closed, which SetArenaGate checks against the game before it opens it.
[[nodiscard]] bool ArenaGateHeld();

// Optional, set before the game thread starts. Without it the gate still blocks and opens.
void SetReceiveHit(memory::Address address);

// The first direct hit of an attempt, consumed only on the game thread. Taking it rechecks
// the pawn and the held brush. Dropping a notice never rearms a player still in contact.
[[nodiscard]] bool ArenaDenialPending();
[[nodiscard]] Result<bool> TakeArenaDenial(ue::GameThread game_thread);
void DropArenaDenial(ue::GameThread game_thread);

// On the game thread, before the mod unloads: opens an arena this module closed, as SetArenaGate
// does. Logs a failure, as nothing after it can.
void ReleaseArenaGate(ue::GameThread game_thread);

#ifdef CVAP_DEV
// Exercise the installed observer on unrelated components without dispatching game events.
[[nodiscard]] Result<void> CallArenaObserverIdle(ue::GameThread game_thread, int calls);

// For the bosses suite: finds each loaded boss arena the object walk finds in its own level's
// actors as the gate does (ue::FindLevelActor, within the gate's cap), and returns their count.
// Fails on the first one the lookup misses, so the unreflected ULevel::Actors offset and the cap
// are checked in the game.
[[nodiscard]] Result<int> CheckLevelActorLookup(ue::GameThread game_thread);
#endif

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_ARENA_GATE_H_
