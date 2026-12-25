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
    The inventory snapshot boundary and the final file writer still need to be located.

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

## Open

*   #74 needs a confirmed native writer and loader boundary, range and size tests for the
    carrier, and a round trip using the actual library binding. Check first-save, autosave, slot
    switching, title return and hot reload paths. Verify finite bounds, invalid payload handling
    and unmodded compatibility.
*   #18, using #19, should exercise two distinct saves and an older-save restore on the same
    slot. Test crash or interrupted-write boundaries, a non-idempotent item, held receipts and pickups.
    Compare both the binding and observable game effects on each load.

[spec]: https://github.com/kylebartz/game-mod-libs/blob/05ca3206ac2be5d16e9a17c051301acae2a435f7/archipelago/SPEC.md
