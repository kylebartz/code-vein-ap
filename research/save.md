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

## First-save completion

Static inspection of Steam 1.53.93354 for #96 found that the character `Save` body and
the `SaveASync` worker call the same native writer. The writer returns a boolean. Both
callers set a result byte on `AppSaveManager` to 0 before calling it and to 1 on success
or 2 on failure. The async caller's result update is recognizable by
`48 8B 8B ?? ?? ?? ?? 84 C0 0F 94 D0 48 83 C1 30 FE C0 88 83 ?? ?? ?? ??`.
The SDK exposes `/Script/Extensions.AppSaveManager:GetLatestResult` alongside
`SaveASyncIsDone`. The candidate completion implementation reached from the async task
returns true on the path where the work pointer is null. A result byte can outlive its
request. To enable AP during creation, the mod needs proof that a successful write
belongs to the current character snapshot, including its binding ID and selected slot.
The carrier write in the save guard confirms only the live table contents.

Static inspection of `/Game/Maps/MainGame.MainGame_C:ExecuteUbergraph_MainGame` found
that Avatar Creation holds a transition token. The `FieldAsHost` branch calls
`SaveASync(self, -1)` after setting `charamake`. It waits on `SaveASyncIsDone` and
retries the same save if `GetLatestResult` is false. Success withdraws the token and
advances the transition. The two cooked requests for `StartGameWithNewlySavedata`
both run from `AvatarCreation` to `FieldAsHost`. The SDK identifies that argument as
`InTransitionEvent`. AP classifies creation by
`/Script/Extensions.AppFlowTransition:GetTransitionEvent`; the transition object's
name remains the journal's description.

The async implementation publishes the task after the native capture at the signature
`48 89 35 ?? ?? ?? ?? EB 0A 48 89 DE 48 89 1D ?? ?? ?? ?? F6 C3 01 74 ?? 48 8B 8D F8 00 00 00`.
The guard pairs an idle task pointer with a save-attempt number before entering the
original call. The post-call observer records the attempt only if the native
task is published. When the transition settles, AP checks that attempt against
its prepared snapshot and verifies the live slot and carrier ID before attaching.
An ordinary title load also supplies evidence for attachment.
During creation an earlier character's carrier supplies neither verification nor a
destination for the new character's pickup evidence. Pending evidence stays with
the prepared save ID or the current field session until the new snapshot is proved.
A retry with an existing carrier must match the prepared slot and save ID before
the native writer runs. The mod keeps the same ID when it has to prepare the
carrier again for the same slot during creation. The host records whether Offline
creation is awaiting its first preparation, recovering an interrupted carrier
write or readback, or awaiting verification of a prepared snapshot. The flow must still
report AvatarCreation for preparation to resume before the first snapshot.
The save guard confirms Offline mode at capture, even if the mode was
unavailable when the resumed flow was first observed.
An interrupted write can replace only a compatible invalidated carrier for the
retained slot and ID with Offline mode confirmed. A failed final readback can
retry with the same ID if the complete live carrier matches the expected
initial record for that slot. An earlier publication carries no authority after
the failed rewrite. Neither case proves durability. A transient field
observation of another slot leaves the prepared identity intact. A prepared
snapshot can authorize a matching native retry. In either generation, an eligible pickup
can wait in session recovery if the current Offline field has the matching
prepared slot and carrier ID.
The old attempt's publication evidence ends at DLL shutdown. Once preparation
was interrupted, a genuine title load verifies the saved carrier before AP attaches
or reports the pending pickup.
The explicit-slot `IsExistSaveFile` uses save-manager state and is unsuitable as a
read-only persistence probe.

On Steam 1.53.93354, the first guarded snapshot for a new Offline character went to
slot 1. The journal recorded `NewGameSaved`, followed by first-save verification
and attachment of the 106-byte binding while still in the new character's field.
A separate process continued Offline from a hash-verified copy of that first
GameData, without any prior check logs. It created an unbound log whose save
ID matched the carrier ID read in the first process. A separate title Load of
an existing vanilla character reached `SaveLoaded` and was refused
with instructions to create a new Offline character with the mod active.

With the fixed MultiServer 0.6.8 rig unavailable, taking Add4 wrote check
`591001` to that character's unbound log. When the rig became available,
the mod merged the pending check and confirmed it. Dropping and restoring
the connection left `591001` checked in the same server slot. The server
accepted the repeated report without a second award.

In a separate process without Frida, hot reload restored the bound 124-byte
carrier for slot 1. The 16 in-game suites passed with the Underground boss
arena loaded. The first tick after that reload took 45.4 ms and the longest
production queue step took 3.3 ms. A cold first tick took 50.6 ms, an instance
of the existing first-tick budget issue tracked in #89.

The first measurement of the task-publication observer took 80.9 µs while
it still resolved the active slot and called AP from the native return path.
After moving that validation to the settled transition, a fresh Offline
creation exercised one armed callback at 600 ns. The separate save guard
took 146.9 µs and the binding-load job took 2.8 ms. That character attached
in the initial field and restored slot 2 after a clean hot reload.
The arena run of `task game-test` passed all 16 suites on the same build.
It measured 1,000 idle observer calls at 18 ns mean, with a 45.4 ms first
tick and a 3.0 ms longest production queue step.

On Steam 1.53.93354 with `05bbee6`, an early development reload during
AvatarCreation resumed creation. The new Offline character saved in slot 2
and attached in the first field. A second new character exercised the
automatic reload after its first snapshot in slot 3. The old host logged
completed shutdown and hook removal 33 ms after preparation, about 19 ms
before the previously absent GameData file was created. The new generation
needed a title load before attaching. Offline Continue opened the same
hash-verified GameData, attached its AP identity and kept it through a
clean reload. The three characters retained distinct IDs.

On this build, one armed first-save observer took 200 ns. The save guard
took 210.7 µs separately. The settled tutorial `task game-test` exited
nonzero with 15 suites passing. The bosses suite skipped because the
tutorial had no boss arena loaded. Its idle observer measured 1,000 calls
at 18 ns mean and 100 ns worst. The first tick after reload was 45.0 ms.
The earlier 16-suite result was from the separate arena build above.

The [Steam evidence and deferred risks on #96][first-save-evidence] record
two portable failure cases involving missing or damaged AP data after a
failed write. Steam completed the natural save paths in this run.

[first-save-evidence]: https://github.com/kylebartz/code-vein-ap/issues/96#issuecomment-8101284469

### Verification after loading

**Post-save consent (#99, portable).** An attached unbound character uses the same
[confirmation](connection-ui.md#archipelago-boundary) after New Game, Load and Continue.
Attachment alone does not authorize reporting. While waiting, configured check placements
refuse interaction and stay in the world. An old unbound log can still contain checks.
The offer counts those entries and the library merges them only on confirmation.

The host can hold earlier evidence for a character whose first snapshot was still pending.
It remains separate from the library's check count until binding. The same applies to an
Oliver win if the arena could not be closed (for example, a fight already under way).
His reward guard can still withhold the weapon. That evidence can survive a mod reload
but is lost if the process exits before it is reported. The portable tests exercise this
fallback. They do not establish that a player can reach the fight before consent on Steam.

Load Game and Continue attach only after the field settles. The binding-load job reads the
active character's own carrier and decides from it alone. A character without a carrier stays
vanilla and unattached. An unreadable carrier attaches nothing. A bound character of the other
kind of room attaches for identification only. It cannot connect automatically, receive items
or claim placements, even if the configured server matches its saved seed and slot.
The library refuses a save bound to another
seed or slot (`BindingProblem`). With a room configured, the field then shows one native notice
for that load (#99):

*   no carrier: "No AP record. Quit to the title and load another or start a new Offline game."
*   a header, length, padding or binding that can't be decoded: "This character's AP record
    can't be read. Quit to the title and load another." An invalidated record is a write in
    progress or interrupted, and a failed slot lookup is retried, so neither is called damage.
*   the other kind of room, or the attached binding's own `BindingProblem`: "This character
    belongs to another room. Check your server or load another." A later `Connected` drops the
    second reason untold.

Each text starts with "Archipelago: ". It is held to the Online warning's length, the longest
seen whole in the popup ([Notice runs](pickups.md#notice-runs)). So the first one says "AP record"
and leaves out "this character". An eligible unbound or bound character and a new character
before its first snapshot get none. Online keeps its own warning. The notice waits for the field
HUD like that warning and is dropped at the title, a new game or another load. Portable tests
only (`tests/ap/resume_test.cc`); no Steam run.

**The way back** (static, Steam exe and the decoded Blueprints, W41). The notices point to the
stock route, and the mod takes no part in it:

1.  The field menu's `GameExitMenu` piece runs `ProhibitedActionChecker:CanAllowGameQuit`. If
    quitting is refused, the menu stays Idle.
2.  Otherwise it opens the `GameExit` Yes/No dialog, which opens on No. Yes checks again, and
    while quitting is refused it is dimmed and plays a refusal sound.
3.  Option 2 calls `AppSaveManager:SetThrough(true)`, then `BP_FieldMenuUIComponent_C:QuitGame`,
    which requests `QuitGameNormaly` to `Title`.
4.  "Press Any Key", then the network choice.
5.  Load, where the player picks a row. Continue's target is unchanged, so Continue would load the
    same character again, and Load opens on its row.

`SetThrough` (body `0x146D56550`) stores its bool at the manager's `+0x2FA`:

*   The `Save` and `SaveASync` bodies (`0x146D46ED0`, `0x146D48210`) are the only readers found
    of that byte, and they skip their work while it is set.
*   `Load` clears it, as do `AssignNewSaveSlot`, `ClearSaveData` and the constructor.
*   `SysSave` doesn't read it.

The Mistle's "Save and Return to Title Screen" runs `SaveASync` before the same transition, and
wrote a save live ([chests.md](chests.md#save-title-return-and-cold-continue)). The notices
don't name it, and they don't name a menu piece either: the game's own labels weren't read.

#### Limits of the return trace

*   Other native writers may exist. The trace did not establish whether quitting writes the
    system save (CommonData). Neither file was checked live after quitting from the field menu.
*   Nothing sends the player back automatically. #99's return of an ineligible Continue target to
    character selection is still open beyond this advice.
*   A redirect at the title needs input hooks and, after a restart, a pre-load eligibility source
    (none exists, [Load menu labels](#load-menu-labels)).

## Held Found budget

Issue #98 pinned game-mod-libs `e64ae13` ([its specification][spec-held-found]; the exact
main push CI run 51994964183 passed all six jobs). Verified against the published archive by the
portable tests in `tests/ap/binding_budget_test.cc` and `tests/ap/runtime_test.cc`; no game
was run.

The API reports a Found batch by location: `MarkFound(location)` after a grant and
`MarkFoundHeld(location, kind, reason)` for a deferral, with the same calls on a Found retry.
A verified receipt takes precedence over the retry, even from the offline cache. Once the live
receipt reaches the handled prefix the hold is indexed and uses the ordinary hold calls.
`Check(location, OwnItem::kAlreadyGiven)` can return the appended
`CheckResult::kRetryGrantReport`: the check is logged but the grant evidence is not. Repeat the
same call, without granting again, before pulling items or saving the grant. The development
rig reports with the default `kDeliver`, so `check_recovery.cc` logs that result as an error.

`Encode()` writes version 1 unless `held_found` is nonempty or an indexed hold reason is the
literal `-`. Version 2 adds `held_found <count> ...` before `name`, `held_found 0` when only a
dash requires it, and writes a literal dash as `%2D`. The writer returns to version 1 once
neither remains. A version 1 line written by hand from 790510d's format, with `-` for an
empty reason, decodes to the same fields and re-encodes byte for byte.

The carrier keeps its byte length in its own key and needs no terminator, so the encoded line
itself has the full 4,096 bytes (`kSaveRecordLimit`). With `B` the version 1 bytes of the same
base fields, `H` held Found items with raw reason lengths `r_i`, and `D` indexed dash reasons,
version 2 is at most `B + 12 + digits10(H) + Σ(56 + max(1, 3·r_i)) + 2·D` bytes. The tests
check the bound with the widest IDs and flags and fully escaped reasons, round-trip both
versions through the carrier, accept a version 2 line of exactly 4,096 bytes and reject one
more. `WithBinding` accepts a growth that fills the carrier exactly and refuses one byte more
before invalidating the record or running the effect.

`WithBinding(max_growth)` is the only budget, against the live encoding. Delivery (#76) passes
the worst case of everything one operation may change, computed from `client.Binding()` at
that moment, without a separate ledger:

*   each new Found hold: 56 + max(1, 3 × reason bytes), plus 12 + digits10(H) for the first
    one, or the digit growth of the count once version 2 is in use;
*   each new indexed dash reason: 2 more bytes, plus the version 2 header if it is the first;
*   base growth: the applied count's digits, new indexed holds and their reasons, and the pickup
    grant an `OwnItem::kAlreadyGiven` report records (its retry adds no second grant), all at
    three bytes per escaped byte;
*   a retry for a held location or reconciliation to an indexed hold may replace an entry
    with a longer reason: count the new reason in full rather than the difference.

If the bound does not fit, apply nothing and leave the item pending in the library. The
encoded line shrinks again as holds resolve. The 4,096-byte live round trip
[above](#character-snapshot-integration) used version 1; #76 should repeat it with a held
Found item before relying on version 2 in a native save.

### Delivery budget

Issue #76 delivers one item per binding operation. `DeliveryGrowth` in `src/ap/delivery_policy.cc`
takes the largest growth of every report the item can end in, from `client.Binding()` before the
effect: `MarkFound` adds one pickup and may lengthen the pickup count. A new held Found entry takes
the specification's 56 bytes plus `max(1, 3 × kMaxReasonBytes)`, and the first one adds the 13-byte
version 2 section. A retried location counts its new reason in full. A new indexed entry moves N on
and may add a held entry with its index, kind and escaped reason. A held index retried counts its
new reason. The portable tests in `tests/ap/delivery_test.cc` check the bound against the library's
own `Encode()` after each report, with the widest IDs, an `applied` count crossing from 9 to 10, and
a reason of `kMaxReasonBytes` percent signs. Shrinking any term in the bound fails them. If the
bound would pass 4,096 bytes nothing runs, the item stays first in the library and deliveries stop
until the character is loaded again.

On Steam 1.53.93354, a local probe build (not committed) mapped the rig's own reward to a Regen
Activation Factor. A cold Offline load knew no Regen option, so Add4's Found item was held with the
Regen reason. The probe then added unscouted pickups until `Encode()` was exactly 4,096 bytes,
starting `archipelago-save 2`. A native `AppSaveManager:Save` read back 4,096 bytes with 324 pickups
from the live table. After a cold Continue the mod logged `restored slot 1 (4096 bytes)`. On
connection the retry's bound did not fit, so deliveries stopped although clearing the hold would
have shortened the binding. Such a character receives nothing more until a release that counts the
shrink; the specification's Held Found budget leaves that to the mod. #76 keeps the conservative
check before any effect; [#106](https://github.com/kylebartz/code-vein-ap/issues/106) tracks the
retry at full capacity. The rig's characters stayed far from the limit: their bindings were 106 to
124 bytes.

The library offers no way to make `MarkFound`, `MarkHeld` or `MarkFoundHeld` fail, or to make
`Check` answer `kRetryGrantReport`, so the repeated report and the retried grant report have no
failing test. They are covered by reading the code only.

## Load menu labels

Steam 1.53.93354, #93. Static evidence comes from the SDK dump and the native code. The live
results come from disposable Offline copies with the mod built from `b41c105`. The probe was
a display-only Frida script; it changed no save.

**The native list.** `WDT_SaveDataLoad_C` fills one `WDT_SaveDataSlot_C` row for each entry of
`TitleMenuUIComponent:GetSaveInfos`. The entries are copies of `AppSaveManager.SaveInfos`
(`TArray<STR_SaveInfo>`, 0x98-byte entries). `OnPopulateSaveSlotWidget(Index, SaveSlotWidget)`
receives the list index, and the confirmed row loads that entry's `SlotId`
([dispatch](connection-ui.md#title-and-field-dispatch)). `STR_SaveInfo` holds `SlotId`,
`PlayerName`, `PlayerLevel`, `CodeName`, `PositionTag`, `PlayTime`, `WriteTimeText`,
`BossKillCount`, `IsCorrupt`, `IsLostDLC` and an unreflected `OpenedKeys`
(`TArray<FString>`). None of these fields carries the `CodeVeinAP_Binding_` record. The row
widget has separate text blocks for name, code name, level, area, play time and date, and
`UpdateSlotSavedata(IsCorrupt, IsLostDLC)` switches its state.

**Continue's target.** The native `GetContinueSlotIndex` (thunk
`/Script/Extensions.AppSaveManager:GetContinueSlotIndex`, jump stubs to the body) scans
`SaveInfos` (data at `+0x118`, count at `+0x120`, stride 0x98) for the entry whose `SlotId`
equals the manager's `int32` at `+0x108`. It returns that list **index**, or 0 when none
matches or the list is empty. It writes nothing. Map the index through the same `SaveInfos`
to get the slot. Index 0 is also the not-found result, so compare the entry's `SlotId` with
`+0x108` before relying on it.

**What Continue loads** (static, Steam exe, #105). The body (`0x147687DF0`, reached from the exec
thunk `0x1476B9310` through the stub `0x1409FFED0`) takes the manager from the world's
`AppGameInstance` at `+0x158` (the reflected `SaveManager`), returns 0 if that object is pending
kill, and compares each entry's `SlotId` (`+0`, stride 0x98) with `+0x108`. `Load(-1)` does not
use the index: the `Load` interior that the mod's `character_slot` signature matches copies a
nonnegative argument into the active slot `+0x104`, and for a negative one copies `+0x108` there
if it is nonnegative (otherwise `+0x104` keeps the previous character). So Continue loads
`+0x108` whether or not the list holds it; the list and the index only describe it.

**The boot diagnostic** (#105, offline fixtures only). `tools/frida/boot.js` used to print the
index as "slot": a sparse list `[1, 4, 7]` targeting slot 4 printed `slot 1`, and an empty
list, a stale target or a target not in the list all printed `slot 0`. It now reads, in one
game-thread tick, the manager through `GameplayStatics:GetGameInstance` and
`AppGameInstance.SaveManager`, the reflected `SaveInfos` (offset, `STR_SaveInfo` and its size
and `SlotId` checked against reflection), `+0x108` and the index. Both objects must be live
first (`ue.isLive`: `InternalIndex` within `GUObjectArray`, that slot holding the object, neither
`Unreachable` nor `PendingKill`, every read readable): the native body returns 0 for a
pending-kill manager, and with the target in row 0 the first version reported that row as the
target. It names a slot only when
exactly one row holds `+0x108` and the index names that row; otherwise, and on another build or
any failed read, it prints `unknown` with the reason. The report reads only, and Continue
dispatches once as before. `tools/test_frida_boot.cjs` covers the first and a later row, sparse
lists, the ambiguous zero, an empty list, no target, a stale target, an index naming a
different character, a duplicate `SlotId`, an unsupported build, a changed entry type, failed
lookups, and a pending-kill, unreachable, out-of-range, mismatched or unreadable manager slot
(and a pending-kill game instance) through a fake title tick. Not run in the game.

**A verified slot is not an AP identity.** The diagnostic's slot is the game's `SlotId`: which
file Continue reads. The bound seed and slot name are only in that file's `ValMap` carrier. Read
only, before a load, no existing source gives them:

*   `SaveInfos` and `STR_SaveInfo` (including `OpenedKeys`) carry no binding (above, and live).
*   The GameData file holds the carrier encoded; no reader of that encoding exists.
*   The library's files are named by seed and slot or by `save_id` (`slot-<seed>-<slot>.checks`,
    `unbound-<save id>.checks`, `merged-<save id>-into-<seed>-<slot>.checks`); none names a game
    `SlotId`, and the `save_id` is itself in the carrier.
*   The live `ValMap` at the title holds only the last character loaded in this process (zeroed
    on a legacy switch, above), possibly ahead of or behind its file; it says nothing about the
    other rows and is not that file's state.
*   The runtime keeps no per-slot record of identities it verified.
*   `TempLoad` and the explicit-slot `IsExistSaveFile` change manager state (below).

So a pair shown before a load needs new work, one of: (a) a read-only decoder of GameData's
encoding, reading the file off the game thread (unresearched); (b) an index the mod writes
outside the save after each verified load and each completed native write (`SlotId`, the pair,
and the GameData file's size and SHA-256), trusted only while the file still hashes the same,
which the library's specification requires to be documented as a separate file that can get
out of step; or (c) showing the pair only after the native load has verified it, which is not
"before loading". Until one exists, every row stays `Unverified`.

**The list cannot verify eligibility.** The carrier lives in the per-character
`GameProgressFlagTable.ValMap`, inside `AppSaveGame.__buffer` of GameData. The sampled
buffers are encoded: no `IAF_` keys appear in four 3 MB GameData files or their CommonData
file. Parsing the encoded files is outside this study. Until the existing runtime has verified
a character's identity at load, the menu labels it `Unverified`. Slot number, timestamps,
the last room and Continue's target never establish eligibility.

`AppSaveManager:TempLoad(SlotId)` deserializes a slot through the same path as `Load`,
replaces the manager's `SaveGame` (`+0x2F0`) and calls a state routine. It is not a
read-only preflight. Neither is the explicit-slot `IsExistSaveFile`
([connection menus](connection-ui.md#title-and-field-dispatch)). The title-side SaveInfos
update runs behind obfuscated jump trampolines. Whether it decodes whole files was not traced.

**The list, live.** Four disposable slots were staged: two characters the mod created (slots 0
and 1), a vanilla copy (slot 2) and a copy truncated to 1,000,000 bytes (slot 3). Across three
game starts and a mod hot reload, Load listed all four in `SlotId` order. The truncated slot
showed level 0 and an empty name, with `IsCorrupt` 0, and its date was the current time at each
start while its file was unchanged: the native list does not flag every unreadable slot.
`OpenedKeys` held DLC and bonus keys (`BNF_…`, `DLC_Pack…`), none from the mod; the vanilla copy
had none.

**Continue, live.** `GetContinueSlotIndex` returned index 1 (slot 1), and Load opened with its
cursor on that row. Continue loaded slot 1. The mod logged `character binding: restored slot 1`
and the character entered the field. Loading the vanilla slot 2 from the list also worked; the
mod logged `character has no Archipelago binding` in its log only, so the player saw nothing.
Neither load wrote a save: every staged file kept its hash. After a native save on slot 2,
Continue targeted slot 2.

**Not tested.** Slot 0 was not loaded, so whether it was bound or unbound was not observed. Loading
or continuing into the truncated slot 3 was not tried. No list without an eligible character was
staged. These checks are deferred to
[#99](https://github.com/kylebartz/code-vein-ap/issues/99), which records them.

**Demonstration labels.** These labels came from the probe's parameters, not from detection.
Appending `[AP demo]`, `[Non-AP demo]` or `[Unverified demo]` to the row's `Text_PlayerName`
showed in the native rows and stayed while the cursor moved; the other fields kept their native
text. Rows are filled through `WDT_SaveDataLoad_C:PopulateWidget(Index, Widget, scrollerId)`
during `OnOpen`; `OnPopulateSaveSlotWidget` does not pass through `ProcessEvent`. After the probe
ended, reopening Load showed the native names again.

**Forced Continue routing (demonstration).** With slot 2 as Continue's target and the probe told
to treat it as ineligible, Decide on Continue was redirected before it ran: the probe called
`MenuBase:SetSelectedMenuPiece(Load)` when `WDT_TitleMenu_C:InpActEvt_Decide` came with
`SelectedMenuPiece` (`+0x298`) on `Continuation`, and rewrote the piece of
`OnMouseLeftClickMenuPiece` for a click. The native Load list opened with an explanation in
`Text_EditTitle` and its cursor on slot 2; nothing loaded, and Back returned to the title with
New still available. `CurrentMenuPiece` (`+0x3A0`) is the last decided piece, null on the first
keyboard Decide, so the highlight is `SelectedMenuPiece`. The Load widget is reused and `OnOpen`
does not reset `Text_EditTitle`: the explanation stayed after the probe ended, so whoever sets it
must restore the native title. With no redirect, Continue behaved as vanilla.

**MVP decision (#99).** Keep native Load and Continue. Verify eligibility and the binding
from the character after loading, before connecting or allowing AP play. Neither a slot
number nor the Continue target identifies a room. Defer save card labels and pre-load
seed and slot display until after the MVP. The supplied labels above demonstrate presentation
only. See [connection menus](../docs/scope.md#connection-menus).

## Open

*   #76 delivers one item per carrier commit ([Delivery budget](#delivery-budget)). The longest
    delivery step measured live was 933 µs. A held Found item retried at full capacity stops
    deliveries, as measured above
    ([#106](https://github.com/kylebartz/code-vein-ap/issues/106)).
*   #18 ran [completed-save, older-save and stopped-before-a-save loads](ap-test-rig.md#save-reconnect-and-rollback)
    with a spent item, an offline pickup and held receipts: each load matched its binding.
    A stop during the save's file write is untested.
*   [#99](https://github.com/kylebartz/code-vein-ap/issues/99) verifies the loaded
    character before AP play. On Steam, verify the [field notices](#verification-after-loading)
    and the manual return through the field menu to Load. Compare the character and system
    saves before and after quitting. Automatic return to character selection for an ineligible
    Continue target remains open. Test an unbound character, a damaged slot and a list with
    no eligible character.

[spec]: https://github.com/kylebartz/game-mod-libs/blob/05ca3206ac2be5d16e9a17c051301acae2a435f7/archipelago/SPEC.md
[spec-held-found]: https://github.com/kylebartz/game-mod-libs/blob/e64ae13e705be261030c705ff03971e2102e0512/archipelago/SPEC.md
