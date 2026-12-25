# Chest openings and contents

Steam 1.53.93354, with Offline disposable saves at the Underground Entrance, 2026-12-24.
The independent census in [locations.md](locations.md) has 57 placed item chests. Each
has one `SpawnItemInfos` row, and all 57 rows name `BP_FieldTriggerItemWithin_C`.

## Native calls

| Reflection path | Steam 1.53.93354 evidence |
|---|---|
| `/Script/Extensions.ChestBase:Server_SetChestState` | The thunk at RVA `0x7E77F10` calls `_Validate` through slot `0x6F8` and `_Implementation` through `0x700` at thunk offset `+0x95`. Both chest vtables use stub `0x6C01A0` → `0x6A243E0` for the setter. It writes `ChestState` before calling the spawn event. |
| `/Script/Extensions.ChestBase:SpawnContents` | The thunk at `0x7E7CA40` calls slot `0x730`. The base implementation returns false at `0x48F360`. The item chest's slot points to `0x6FEF40` → `0x6B0D960`, and live openings reached that override and returned true. |

The patterns and search widths are in `src/build/internal/build/signatures.inc`. The
`chests` live suite checks both resolved bodies, with the spawn function declared on
`ItemChestBase` to select its vtable. The observer hooks the setter. The suite's idle
calls write Wait to a class default object already in Wait. The setter only runs its
opening path at Opened.

## Order and identity

Live openings went from Wait to Opening, then Opening to Opened 29–30 ticks later.
The second call contained the item chest's spawn call. Restoring previously taken chests
on respawn went directly from Wait to Opened and the spawn override returned false.
The observer records the completed player transition and checks the resulting state
through the typed field before emitting. It copies the actor name, map and package,
the hold key and value, the configured article, count and grind, and progress changes
from the opening tick. The job rechecks the actor's slot, and a save change cancels old
observations. The census does not author a hold name on these actors. The live default
is `State`, already shared by ground items, so it is evidence of the outcome.

The three sampled spawns called
`FieldTriggerBase:ProcessInputButtonEvent` and `ProcessFinish` on
`BP_FieldTriggerItemWithin_C` instances within the opening tick, without a second player input.
`bGetItem` changed from false to true, and `bIsHoldStateExec` was false on the spawned
actor. The transient actor still had a `HoldStateFlagName` string. The chest's own hold
component changed `State` from false in Opening to true in Opened.
Each acquisition changed an article progress flag through `SetGameProgress` on that
same tick. The journal gave one `ChestOpened` and no `LocationTaken` or `ItemGained` per
chest.
`ItemGained` observes the item component RPC used by the ground consumables in
[pickups.md](pickups.md). The sampled equipment gains followed another path.

The pickup observer excludes the spawned class both when correlating a gain and when
remembering the elected actor for a hold-only pickup. The class comes from the live
actor, and the observer does not resolve a Blueprint at first tick. This also covers a
contents actor that happens to reach the ground-item evidence paths. Opening and contents
collection can occur in one tick, so tick, article and flag alone cannot distinguish
separate placed locations.

## Census comparison

The journal level is `St02_Underpass_GameBP`, the map basename in the census. The following
sampled names and `SpawnItemInfos` articles matched the census.

| Actor | Contents | Article | Opening tick | Same-tick flag |
|---|---|---|---:|---|
| `BP_ItemBox_638` | Queenslayer Greatsword ×1 | `DA_WeaponArticle_LargeSword_A` | 3927 | `WAF_LargeSword_A` |
| `BP_ItemBox4_2171` | Blue Hounds ×1 | `DA_JinkakuArticle_Drape2` | 6075 | `JAF_Drape2` |
| `BP_ItemBox3_1607` | Queenslayer Thorn ×1 | `DA_JinkakuArticle_Longcoat8` | 6530 | `JAF_LongCoat8` |

## Verification

The first hot reload passed 13 suites, with 1,001 calls to the chest state observer at
17 ns mean and a 41.6 ms first tick. During the three openings the observer averaged
850 ns over six calls, the mod's tick work averaged 8.7 µs, and the longest queued step
was 118.5 µs. The replay added no object-array walks.

A later replay on the unload-safe observer produced one `ChestOpened` for the Queenslayer
Blade (`BP_ItemBox7_4718`, `DA_WeaponArticle_Sword_A` ×1), matching the census. It recorded
`State=true` and `WAF_Sword_A` at tick 2840 and no second location. The two setter calls
averaged 800 ns, tick work averaged 8.1 µs, and the longest queued step was 107.3 µs.
The post-play hot reload passed all 13 suites with a 40.1 ms first tick.

## Open

*   #9 will compare the observed actors more broadly with the census and choose the table keys.
*   The exact serialized hold identity and safe vanilla suppression point remain M4 work.
