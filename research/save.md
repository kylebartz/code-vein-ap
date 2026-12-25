# Save format and Archipelago binding

Steam 1.53.93354, #17. The byte observations and game experiments use disposable Offline
saves. The [pinned library specification][spec] defines the binding and the mod's obligations.

## Files and save objects

*   The Steam save directory contains account directories. The sampled account had
    `CommonData_Slot0v008.sav` and per-character files named `GameData_Slot<n>v011.sav`. A test
    set with CommonData and one GameData file was enough to load the character Offline.
*   Both files started with the four ASCII bytes `GVAS` and contained `Shift-310-DEV` in the
    header. The sampled files were 19,714 and 3,029,246 bytes respectively. This identifies the
    outer save container. It gives no layout or compatibility guarantee for the payload.
*   Steam SDK reflection identifies `/Script/Extensions.AppSaveGame`, a `SaveGame` subclass
    with `__save_object_count` and `__buffer` (a byte array), and
    `/Script/Extensions.SaveObject.DataArray`. A separate subclass,
    `/Script/Extensions.SaveGameBinary`, has members such as `__uint8array` and `SaveObjects`.
    The presence of those fields alone does not establish their use in the character save.
*   `/Script/Extensions.AppSaveManager:SaveASync` takes `WorldContextObject` and `SlotId`.
    The same class exposes `Save`, `SaveASyncIsDone`, `Load`, `GetContinueSlotIndex` and
    separate `SysSave` and `SysSaveASync` functions. These are reflection entry points.
    The character entry points are traced under [Character snapshot integration](#character-snapshot-integration).

## Character save round trip

The [progress table](engine.md#the-progress-flags-setters-and-loads) has
`/Script/Extensions.GameProgressFlagTable.ValMap` (`TMap<FString, int32>`). The
disposable probe packed a 138-byte binding-shaped line, including a held entry and a pickup,
into 35 little-endian integer chunks under new `CodeVeinAP_Probe_` keys. It stored the byte
length in one more key. It wrote via `/Script/Extensions.AppSaveManager:SetGameProgressInt`
and read via `GetGameProgress`. The baseline returned zero for the absent length key. After
writing, the reconstructed bytes matched the input. This differs from the known behavior of
writing an unknown **boolean** symbol through `SetGameProgress`.

In the same session we granted 1,234 Haze and one unused factor of each kind at Underground
Entrance. The character file's hash stayed at baseline until we rested at the Mistle. Resting
changed both GameData and CommonData. A fresh process continuing Offline read the same
138-byte payload and 1,234 Haze, with both unused [Regen Factors](regen.md) present.

With the game stopped, we then replaced only GameData with the hash-verified pre-grant
version. We kept the newer CommonData and verified its hash still matched the Mistle
save. Cold Continue returned zero for the payload length and Haze, and zero carried and
stored factors. This isolates the character file as the common rollback unit for the
probe and the sampled item effects.

## Storage recommendation

Store the complete opaque `SaveBinding::Encode()` string in a namespace reserved in the
per-character progress table. Use length and ordered integer chunks, with a versioned
envelope and a size limit verified against the game's serializer and the library's supported
binding sizes. Read key membership explicitly because an absent key can read as zero. Check
that every required chunk is present, validate the envelope and pass the exact bytes to
`Decode()`. Stop deliveries on invalid data. Establish a legacy-save policy before creating a
fresh binding for a character with no record. Test shortening the binding and how to remove
obsolete chunks or ignore them safely. The probe validates the carrier for one small payload.
A production hook and a real client binding were outside this experiment.

The table uses a native serialization path and leaves the outer GVAS layout alone. A custom
save-object record is another candidate if the progress table cannot support the required
sizes or snapshot timing. Its native reader and writer would need separate validation.

Create the unbound binding with `SaveBinding::Create()` before the first character save.
Call `LoadSave()` with the decoded binding when entering a save and `UnloadSave()` when
leaving it. The save snapshot takes `client.Binding()`, including the held list, pickup
records and fingerprint as well as the applied count.

Coordinate grant application and `MarkApplied` or `MarkFound` with the snapshot on the game
thread. Trace nested save requests during the native grant and async saves already in flight.
Each snapshot must contain the pre-grant state and its binding, or the post-grant state and its
binding. Capturing the current binding at completion of an older async save is too late.
Apply the same rule to changes to the held list, pickup confirmations and re-sync. No separate
receipt ledger is needed.

An older save carries its older effects and binding. Pass the restored binding to `LoadSave()`
and let the library offer the missing deliveries again. Discarding unsaved gameplay must
discard its unsaved binding as well. Check logs and caches may have advanced independently.
Server rollback is a different case. On a shorter or divergent server prefix, the library
stops offering items until the rollback is resolved. After an explicit `Resync()`, store
the updated `client.Binding()` with the next character snapshot. Use the returned
`ResyncPreview` to report the outcome.

A per-slot sidecar updated from the save hook has two commits. If the sidecar advances first,
a crash can leave receipts for effects that never made it into the save. If the game advances
first, a stale sidecar can cause duplicate grants. Restoring only a game file, slot reuse and
Steam Cloud with independent sync can create the same mismatches. For fallback research, keep
immutable binding generations associated with the exact completed character save bytes.
Load only a matching generation and stop delivery on a missing, invalid or ambiguous match.
This can detect mismatches and recover older retained pairs. Losing either file still makes
the pair unavailable. Atomic replacement of each file provides no cross-file atomicity.

## Character snapshot integration

Steam 1.53.93354, #74. The reflected `AppSaveManager:Save` and `SaveASync` thunks
both take `(WorldContextObject, SlotId)`. Their final call follows the pattern
`40 0F 95 D7 48 01 C7 48 89 7B 20 E8 ?? ?? ?? ?? 48 8B 5C 24 30`.
The jump stubs lead to the sync implementation at RVA `0x6D46ED0` and async
implementation at `0x6D48210`. Both collect character state on the game thread.
The guards put the binding in the table at entry, ahead of that capture.
The async writer consumes captured state after the request returns.

`AppGameInstance.SaveManager` owns the unreflected active character slot. The
`Load` interior signature starts `85 FF 78 08 89 BE ?? ?? ?? ?? EB 10 8B 86`
and resolves the displacement at byte 6 (`0x104` in the tested build).
`Load` chooses that slot before opening GameData. Continue passed `-1` in the live
trace and the loaded manager held slot 1, matching the single staged character file.
Both writers use the active slot for a negative argument and replace it for a
nonnegative argument. An explicit save to a different character slot is refused while
a binding is active. `SysSave` and `SysSaveASync` are outside this boundary.

Version 1 stores the character slot, positive byte length, and successive four-byte
chunks under `CodeVeinAP_Binding_` in ValMap. The cap is 4,096 encoded bytes.
A missing chunk, wrong character slot, unsupported version, invalid size or failed
library decode rejects the record. Chunks beyond the length are ignored. A character
with an absent namespace is eligible for its first unbound binding during native character
creation with the mod active. Existing characters with an absent namespace are refused. A
damaged namespace stays as-is and the library remains unloaded for that character. Restore
a known good GameData file to recover its binding and corresponding effects.

On Steam 1.53.93354, selecting a legacy character after leaving a bound character at the
title kept the previous character's `ValMap` carrier keys and set every value to zero. A
read-only capture of `/Script/Extensions.GameProgressFlagTable.ValMap` after switching from
slot 1 to slot 3 found the three header keys and chunks 0 through 30, all zero. Slot 3's
GameData matched the historical fixture's SHA-256, and an early build created an unbound binding
on a cold load of that file. The current policy refuses that existing save. The shortest
encoded binding written by the mod was 106 bytes, or
27 chunks. The decoder accepts the zeroed shape as empty only if all header keys and at
least 27 contiguous chunks are present and zero. It rejects a gap, a record shorter than
that minimum, and a failed-write marker. Once the native game has cleared the length,
the decoder cannot tell whether trailing chunks beyond the minimum were lost.
In a separate same-process test, game slot 1 was bound before returning to the title.
Character creation then took its first native snapshot in the free slot 0. The game
created the slot 0 file, and entering the new world restored its own 106-byte binding.
In a native fault-injection probe, the first write to slot 0 failed while the game still
reported the previous slot 1. An explicit retry to slot 0 reused the same ID, and a retry
to slot 2 was refused.

A disposable live client wrote a 119-byte binding with one unbound pickup receipt.
The same client subsequently serialized 4,086 bytes with its accumulated pickups.
Cold Offline Continue reconstructed the same 4,086 bytes through the library. A separate
capacity run wrote the full 4,096 bytes with 306 library pickup receipts; cold Continue
reconstructed the exact line. An operation whose growth bound would overflow that
space was rejected before the game effect ran.
Restoring only the earlier GameData file restored the 119-byte binding and its
original save ID. CommonData and the library check log kept their newer contents.
New character creation took a 106-byte unbound snapshot on the first native save
to slot 0, creating its own GameData. The guard writes the first unbound record
before the native capture. After returning to the title and loading the new character,
the field's queued load attaches the saved record to the library and opens its unbound
check log. Returning to the title and selecting the existing slot 1 restored its 119-byte
binding. A native request to save to slot 0
while slot 1 was active was rejected, both before and after the client attached.
The before-attachment probe left the existing GameData hash unchanged and did
not create a slot-0 file.
The receipt state was produced by the pinned client's offline `Check` API. The
119-byte rollback save also restored 1,234 Haze.

The save preparation is synchronous with the native request. Queueing that work for
a later tick would race the snapshot. A binding operation can defer a nested native
save until the effect and its report to the client have completed. The native writer
then takes one snapshot of the resulting pair. In the reentrant test, a native async
save requested between adding 1,234 Haze and reporting the pickup captured both. A
second effect and receipt were added in the same game-thread job after the deferred
request returned. Memory held 1,555 Haze and two pickups. Cold Continue held 1,234
and the single first receipt. A tracing attempt that instrumented the same addresses
as the mod's hooks interfered with installation. The paired result was repeated with
a boot script that leaves the save functions alone.

The operation checks its worst-case encoded growth against the 4,096-byte limit
before touching gameplay. It invalidates the live envelope until both the effect
and the receipt are ready. If a failure leaves that marker in place, even a game
save after unloading the mod carries a record that the next load refuses. Restore
the last known good GameData file to resume Archipelago for that character.

After a hot reload the library reads the live character table again. The same table
contains successful unsaved updates while the character stays open and reverts to
the on-disk binding when the game reloads the character.

The first unbound write took 174 us in the async guard. At 119 bytes, preparation
took 73 us for `Save` and 80 us for `SaveASync`.
At 4,096 bytes, preparation took 887 us and 941 us, respectively. Idle frames
averaged 16.7 ms before the full-size sample. The two native save calls and their
preparation ran in a sample with a 75.8 ms worst frame. In the smaller sample,
the worst frame was 76.1 ms.

The post-reload suites passed 16 of 16 with slot 1 loaded. The first tick took
46.8 ms and the binding load was the longest queue step at 3.6 ms in that run.

## Open

*   #76 should budget delivery batches together with the carrier commit. The large
    capacity fixture used hundreds of synchronous offline check writes in one dev
    command and does not measure the commit in isolation.
*   #18, using #19, should exercise two distinct saves and an older-save restore on the same
    slot. Test crash or interrupted-write boundaries, a non-idempotent item, held receipts and pickups.
    Compare both the binding and observable game effects on each load.
*   [#93](https://github.com/kylebartz/code-vein-ap/issues/93) tracks whether the native Load
    Game and Continue menus can show only characters eligible for Archipelago.

[spec]: https://github.com/kylebartz/game-mod-libs/blob/05ca3206ac2be5d16e9a17c051301acae2a435f7/archipelago/SPEC.md
