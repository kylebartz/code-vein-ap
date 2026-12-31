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

## Reward boundary

Steam 1.53.93354, Offline, 2026-12-27. Issue #112 traced the first Heavy Axe chest,
`BP_ItemBox2_1139` (`DA_WeaponArticle_Hammer_B` ×1, flag `WAF_Hammer_B`), and tested whether
its contents can be withheld while the opening still runs and persists. The fixture was a
disposable copy of #9's fresh prologue save (`GameData_Slot0` SHA-256 `9440E768…`, chest closed),
moved to the Underground Entrance Mistle with `teleport 1 0`. The deployed mod only observed.
A local Frida probe logged the watched `ProcessEvent` calls with their nesting, hooked the setter
and `SpawnContents` bodies above and the hold-state bool setter from [pickups.md](pickups.md). It
read the chest's state, its hold `State` and `WAF_Hammer_B` once a second from the engine Tick.

**Status:** verified live for the opening order, the withheld contents and the cold Continue.
**Blocker:** this withholding loses the saved open state (below). The vanilla weapon award and
its notice were not traced in this run.

**Assisted positioning.** The probe moved the player once, from the engine Tick, to clear ground
120 units beyond the chest's `Locator`. The player then walked forward normally until the prompt
appeared. Everything else was normal input. The chest evidence below does not depend on the move.

### Opening and cancellation

| ms (probe) | Tick | Call or read |
|---:|---:|---|
| 17531 | 598 | `WDT_FieldTriggerMenu_C:OnOpen`: the generic `Open` prompt (screenshot), no reward shown |
| 28348 | 1247 | walking away: `OnClose`, then `FieldTriggerBase:OnDefeated` on the chest; state stays Wait |
| 38605 | 1862 | returning: `OnElected` on the chest, the prompt opens again |
| 47249 | 2381 | `ProcessInputButtonEvent` on the chest, `InputType=0` (press) |
| 47383 | 2389 | `ProcessInputButtonEvent`, `InputType=1` (release); the prompt closes |
| 48169 | 2436 | `ChestBase:Server_SetChestState(1)`: Wait → Opening |
| 48668 | 2466 | `Server_SetChestState(2)`: Opening → Opened. Inside it: `OnDefeated`, `BP_ItemChestBase_C:OpenImmediate`, `ChestBase:SpawnContents` |

Backward movement held from immediately after the release did not cancel the opening. The
release committed it: Opening followed 47 ticks (786 ms) later, and Opened 30 ticks after that.
Opening also moved the player to the chest's `Locator` for the animation. Walking away before
pressing only closed the prompt. The only cancellable step is therefore the approach. Once
released, a single interaction opens the chest.

### The probe's withholding

For the target chest's own `SpawnContents` call, the probe set `SpawnItemInfos`' element count
to 0 before the override ran and restored it to 1 on return. This is a research mechanism, not
a production hook. Results:

| Read | Before | After Opened |
|---|---|---|
| `ChestState` | 0 (Wait) | 2 (Opened); lid open and empty on screen |
| `SpawnContents` override | | returned 0; no `BP_FieldTriggerItemWithin_C` spawned |
| Heavy Axe carried / stored (host `inventory`) | 0 / 0 | 0 / 0 |
| `WAF_Hammer_B` (`CheckGameProgress`) | false | false |
| Chest hold `State` (the component's getter) | false | **false** |

There was no hold write for the chest during the opening, no article flag and no notice in a
screenshot taken 1–2 s later; screenshots were not continuous. The mod's journal logged one
`ChestOpened` with `hold_value=0` and `contents=1` for `DA_WeaponArticle_Hammer_B`. Those are
the configured contents, not an award. In the vanilla openings above, `State` became true in
Opened. The contents path therefore writes it, but this run did not identify the call.

### Save, title return and cold Continue

Resting at the Mistle wrote `GameData_Slot0` (`D8F25BA5…`, 16:36:10). The Mistle's
`Save and Return to Title Screen` wrote it again (`4B27C53C…`, 16:36:51). About 0.2 s after the
mod's `SaveUnloaded … ViaQuitGameNormaly`, the game process ended without a UE crash dump. The
mod's exception log recorded an access violation inside `ProcessEvent` on the game thread,
called from frames outside the image. **Suspected cause (unconfirmed):** the probe's
once-a-second engine-Tick reads still called into the player and chest after the field had
unloaded. The save had completed first, and the copy that was loaded next equalled that file.

The game was then started fresh, Offline was confirmed and Continue loaded that save. A passive
observer made no game calls. It logged the game's own calls and re-found the chest by name from
memory:

*   At load, the game called `BP_ItemChestBase_C:CloseImmediate` on all six Underground chests.
    There was no `Server_SetChestState` for the target and no `SpawnContents`.
*   The newly loaded `BP_ItemBox2_1139` (one instance) read `ChestState=0`, **Wait**. The Heavy Axe
    was still 0 carried, 0 stored.

**Observed:** the withheld opening was not persisted, and after a cold Continue the chest is
closed again. **Untested:** a second interaction with it. An enemy stood on the route, so the
run did not walk back. Whether a second opening would award the Heavy Axe was not tried. Since
the chest returns to Wait, a second opening would presumably reach the vanilla spawn and pay
out, unless the suppression ran again.

**Conclusion for #113:** emptying `SpawnItemInfos` at `SpawnContents` suppresses the article, its
flag and the notice. It is still unsafe as the chest's suppression point, because the saved open
state depends on the contents path. A boundary has to keep the vanilla `State` write, or the
mod has to write an equivalent one. Neither was tested. The same-tick ground-item approach
([pickups.md](pickups.md#award-boundary)) points to an alternative: null the gain inside the
spawned actor's own interaction and keep the spawn. That alternative was also not tested.

After the run the game was quit from its own menu, and the game and Frida were checked stopped.
The parked original saves, the configuration, the deployment, `winmm.log` and `deployed.json`
were put back under the device lock. All 183 backed-up files hashed equal to the manifest taken
before the run, and no `.cfg` was present. The disposable saves, the run's logs and the crash
trace stay in the developer's ignored `local/` and on the test machine.

## Award call

Issue #113 looked for the one call in a vanilla opening that gives the contents, so the mod can
withhold it and leave the rest of the opening, including the contents path that writes the
chest's `State`, as it is.

**Status:** verified live for `BP_ItemBox2_1139` (Steam 1.53.93354, [window 2](#window-2-2026-12-28-withheld-and-persisted)):
the guard withheld the award, the opening kept its saved `State`, and a cold Continue kept the
chest Opened with no award. The call path itself is from a disassembly of the Steam exe
(`CodeVein-Win64-Shipping.exe` SHA-256 `8fa550fe…`) and the archived #91 and #112 logs, and the
guard's cases are covered by portable tests.

### What the contents' release calls

The #91 log (`p9-chest.log`) has this nesting inside `SpawnContents`, in one tick and without
player input: `OnElected`, `ProcessInputButtonEvent`, `NotifyItemGet` and `ProcessFinish`, all on
`BP_FieldTriggerItemWithin_C_0`. The release reaches the item input override at RVA `0x6AF3270`,
the same body as a ground item's (`pickup_input` in `signatures.inc`). For `InputType`
`ReleaseDecide` (1) and `Force` (4), the override:

1.  reads the actor's `ItemArticle` (`+0x670`) and returns early when it is null;
2.  calls RVA `0x4E3110` at `+0x766` with the player, `ItemArticle`, `ItemCount` (`+0x680`),
    `DegenerationType` (`+0x678`) and `Grind` (`+0x67C`);
3.  then writes its own hold, sets `bGetItem` (`+0x6A0`) and goes on to its finish.

RVA `0x4E3110` is `CharacterHelper:GetItemOrWeaponOrJinkaku`'s implementation. The exec thunk at
RVA `0x7D56610` reads that function's five parameters and ends with a call to it (`award_article`
in `signatures.inc`; sigscan resolves it once). It tests the article for null first. It then
branches on the article's class to the item path, which reaches `RPCServer_GainItem` and so
`ItemGained` (see [pickups.md](pickups.md#award-boundary)), or to the equipment path. The mod's
`give` calls only this function, and its Heavy Axe grants showed the weapon notice
([granting](granting.md#awards)). So the article, its notice and, presumably, its flag all come
from this one call. The flag part is an inference: no grant's flag was traced to it.

Besides the item input override and the thunk (call at `0x7D5676E`), five callers in `.code` call
this body directly, at RVAs `0x62BD510`, `0x696C281`, `0x6AFCEAD`, `0x6AFD790` and `0x6BF6913`.
They weren't identified. A guard on the body sees all of them, so it must recognise the chest's
own call by order and by values, as described next.

### The guard

The AP layer publishes `cv::SetChestRules` with a stable slot per Underground chest, keyed by
level and actor as in `ChestOpened`. Only the Heavy Axe chest has a preview rule. A portable
test publishes all six rules and accepts the last chest, refuses another and clears the table.
The first opening still withholds its award. Both limiting lookup to the first slot and
clearing all accepted releases on one refusal broke the test. The six-rule timing case
matches the last slot after five actor misses. The [Steam Settings trial](connection-ui.md#settings-on-steam)
ran 1,000 such idle calls after reload, with a mean of 425 ns and a maximum of 7.3 µs.
No player opened a chest in that trial. The earlier windows below used a single rule.

A replacing rule takes effect at the chest's own input (below, "Wiring"), and the
opening it accepted arms the guard. The steps run on the game thread, each requiring the one
before it in the same tick:

| Step | Hook | Condition | Otherwise |
|---|---|---|---|
| Arm | `Server_SetChestState` (existing observer, before the original) | Opening → Opened on the item chest whose release the rule accepted, with exactly one `SpawnItemInfos` row with an article; its article, count and `Grind` are kept | any other opening disarms; the restore path (Wait → Opened) never arms |
| Contents | item input (existing observer) | the first `ReleaseDecide` or `Force` after arming is a `BP_FieldTriggerItemWithin_C` with the row's article and count, by a character | any other item release disarms |
| Withhold | `GetItemOrWeaponOrJinkaku` guard (new) | the first award after that release, to that character, with the row's article, count and `Grind`; not a grant by the mod itself | the first award consumes the arming either way |

Only that one award is skipped. The chest's state, `SpawnContents`, the spawned actor, its hold,
`bGetItem` and `ProcessFinish` all run natively. The `ChestOpened` for that opening carries
`award_withheld`, and the log says `chests: withheld the game's award of <actor>`. If the arming
is still unconsumed at the next tick, the mod logs that the opening made no award of its own and
clears it. A save load, an unload, a new game and a reload clear the named chest.

The award guard returns a plain `bool` and can't throw. This matters because a guarded hook
skips the original when its preparation fails (`base/entry.h`), and a failure here would
withhold every award in the game. The mod's own grants (deliveries, `give`) pass through the
guard without asking `chests.cc`.

**Assumptions, all static and unverified live:**

*   Nothing else inside the Opened setter call reaches the award function before the contents'
    release does.
*   The contents' release reaches the item input hook with `ReleaseDecide` or `Force`. The override
    awards for both, but which one the game sends was not logged.
*   Skipping the call leaves the chest's `State` write, and so its saved open state, as in a
    vanilla opening. The #112 finding is that the contents path writes `State`. Which call does it
    is still unknown: possibly the spawned actor's finish, which still runs.
*   The skipped call also skips `NotifyItemGet` and the `WAF_` flag.

**Portable tests** (`tests/cv/pickups_test.cc`, driving the real hooks on the fake engine):

*   the named chest's own award is withheld once, and a second identical award in the same
    setter call is given;
*   an award with no named chest, or with another chest named, is given;
*   an award of the same weapon is given when a ground item of that weapon is released first;
*   an award whose article, count or `Grind` differs from the row is given;
*   an award to another character is given;
*   an award after a placed (non-spawned) item's release is given;
*   an award with no contents release before it is given, an opening with no award logs that,
    and an award after that tick is given;
*   a restored chest (Wait → Opened) is not armed;
*   a save load forgets the named chest.

Each case was seen to fail against a breakage of the code it covers, then restored:

| Breakage | Case that failed |
|---|---|
| the guard always allows | own award withheld once |
| a foreign release doesn't disarm | same-weapon ground item first |
| no target check | another character |
| no article, count or `Grind` check | each of the three row mismatches |
| no spawned-class check | a placed item's release |
| no Opening check (restore path arms) | the restored chest, and the existing chest observer test |
| no actor name check | another chest named |
| the named chest kept across a save load | the save load |
| no end-of-tick clear | the "made no award" log |

Accepting an award with no contents release before it stayed green. The target check alone
refuses it, since the character is known only after the release. The mod's own grants passing the
guard is covered by the code only: the fixture can't run a grant.

### Wiring

The AP layer reports the first Heavy Axe chest (`first_chest`, 611002) on #111's framework. It
shares the ground placements' set of pending placements, their reports, reconnect replay and host
state across a reload. The chest's evidence is a `ChestOpened` with `award_withheld` and a true
`State`; ground evidence with the chest's key matches nothing. In the rig, where the chest is no
check, its rule is vanilla before anything about the attachment is asked.

The rule applies at the chest's own input, since the release commits the opening
([above](#opening-and-cancellation)). The mod hooks `ItemChestBase`'s entry for
`ProcessInputButtonEvent` at the slot of `pickup_input` (`chest_input` in `signatures.inc`). The
sampled chest's input reached the native event. On Steam the entry at `0x618` of `ItemChestBase`'s
vtable (`0x2D1E6C0`, the one `SpawnContents` is read from,
[engine.md](engine.md#hooking-a-member-function)) resolves to `0x6A1D6D0`, by `task sigscan` on the
exe, and the mod hooked it there live (window 3); it is not the pickup input's `0x6AF3270`. It may
be a body other triggers share, so the observer takes only the ruled item chest, compared by name as
the pickup input compares its names. A refused release becomes `ReleaseCancel`, with the pickups'
refusal notice. A replaced release from Wait is accepted, and its opening keeps that rule though the
rule changes in the 77 ticks before Opened. If the body can't be resolved, or another hook already
owns it, the hook is not installed and the mod logs why. Then no release is accepted, nothing is
armed, and every chest stays vanilla. An accepted opening whose character's save can no longer be
recorded when it reaches Opened (a blocked snapshot, or an ineligible character) is logged as an
error and makes no check; the award stays withheld.

Windows 2 to 4 named the chest through a temporary development command, `replace-chest` (1
replace, 2 refuse, 0 clear), which applied only while the AP layer gave the chest no rule, so only
without a config. Window 4 checked the input hook's body, a refused release and the dev `give`
control while the chest was named; window 5 ran the AP layer's own check in generated rooms, after
which the command and its rule were removed.

### Live plan (#113)

The plan windows 2 to 4 followed. A disposable copy of #9's fresh prologue save on Steam, Offline,
with a development build that named `BP_ItemBox2_1139` through the temporary `replace-chest 1`
(since removed), sent after the `teleport` and the `goto` below (a save load cleared it). The
window was capped at one opening per fixture copy and stopped at any unexpected state.

**Route: `goto heavy-axe-chest` (#134).** The on-foot route of window 1 ended in a death at the
first pair of enemies (below), so the plan no longer walks. From the fresh save's prologue, one
development `teleport 1 0` (the Entrance Mistle), then one `goto heavy-axe-chest`: #134 verified
it in the game on Steam, standing the player at `(+99, 0, +103)` from the chest, beside it with the
game's generic Open prompt, the chest untouched before and after
([engine.md](engine.md#positions-and-approach-points)). It moves once, at a `GrantReady` moment,
checks the chest's state before and after, and neither interacts, retries nor writes a flag. No
other move, no health assist, no boss checkpoint, no combat. Before opening, with no enemy
engaged: the chest Wait (one instance, from `nearest` and the chest read), Heavy Axe 0 carried and
0 stored, `WAF_Hammer_B` false. `goto` refusing or failing, an enemy engaging, a death or any
mismatch ends the window without a retry.

**Idle-call safety (static).** The performance suite's idle calls pass a null target and article.
Unarmed, the guard returns true without reading either. The body's first instructions test the
article (`rdx`) and jump to its `ret` at `0x1404E3534` on null, so nothing is read or written.

1.  `task game-test`: the chests suite checks the award guard at RVA `0x4E3110`.
2.  Passive `ProcessEvent` observer (no calls into the game): open the chest. Expect the
    animation, the lid open, no `Heavy Axe` notice (continuous capture over 3 s), Heavy Axe 0
    carried and 0 stored, `WAF_Hammer_B` false, the journal's `ChestOpened` with
    `hold_value=1 withheld=1`, and the log line.
3.  Read the chest's hold `State` through the host. It must be true: the success criterion.
4.  Native save at the Mistle, quit from the game's menu, cold start, Offline, Continue. The chest
    must be Opened (not Wait) and Heavy Axe still 0 and 0. The game restores it by a direct
    Wait → Opened that runs `SpawnContents` (window 2), with no new `ChestOpened`; that is
    expected, not a stop.
5.  Controls in the same window: a `give` of the Heavy Axe while the chest is named (given,
    with its notice), and another chest's opening (vanilla).
6.  `task game-test`'s performance suite: the guard's mean over its idle calls (a null article,
    for which the native body returns at once) against the 1 µs hook budget. The guard is timed
    as a guard, with a 2 ms slow threshold, so the suite judges it by name. Then `task host --
    perf` for the input observer's real calls.
7.  Restore and hash-check everything as #112 did.

If step 3 or 4 fails, the boundary is wrong. Record it and don't wire the AP layer.

**Window 5's plan: the generated rooms.** Window 4 ran the wired controls without a config. The
AP layer's own chest check needs a room: `task ap-generated-room` rooms `c` (seed 113005, seed
name 94771278626731915986) and `d` (seed 113002, seed name 58101706869025490448), from the
packaged apworld as it stands, with `extra_pickups` off. In `c`, Vein's 611002 gives Awake MJ018
(610000) to Vein, a local item that is not a weapon; in `d`, it gives the same item to Script, an
outbound one (each generated twice, the same both times). The fixture is #111's unbound
disposable character (save ID `91a31d3fc6f9d391`), its three files (no `archipelago` folder)
copied as they are for each room and hash-checked, and `archipelago.cfg` naming slot Vein.
Each room boots once: the log must show "character bound to slot 1, 0 offline checks merged" and
`extra_pickups` false, and the session quiet, before any input. Then `teleport 1 0`, one `goto heavy-axe-chest`
and the baseline: the chest Wait and untouched, the generic Open prompt, Heavy Axe 0 and 0,
`WAF_Hammer_B` false, Awake MJ018's count read. One interact opens it. In both rooms: no Heavy
Axe notice or gain and `WAF_Hammer_B` false, `ChestOpened` withheld with a true `State`, then
"sending check 611002" and "confirmed check 611002". In `c` the server sends 610000 back and the
mod grants Awake MJ018 once (+1). In `d` Vein gets nothing and the server shows Script's 610000
from 611002. No reload, revisit or second chest; `task game-test` runs once, last, in `d`. A
binding, setting, baseline, gameplay or count mismatch stops the window. After both, the
development `replace-chest` is removed.

### Window 1 (2026-12-28): stopped on a death before the chest

Steam 1.53.93354, Offline (seen on the title, cursor parked), Steam Cloud off for the game
(`cloudenabled "0"`), a disposable copy of `issue9-fresh` (`GameData_Slot0` `9440E768…`), this
branch's development build, no `archipelago.cfg`, no Frida except one 30 s memory-only read.

*   **Step 1 passed.** `task game-test`: 16 of 16 suites, the award guard at `0x1404E3110`. Its
    1000 idle calls (a null target and article) averaged 19 ns, worst 300 ns, and the game ran
    on: the idle-call safety holds live.
*   **Before the route**, at the Entrance Mistle: `BP_ItemBox2_1139` one instance, `ChestState=0`
    (Wait); Heavy Axe 0 carried, 0 stored; `WAF_Hammer_B` false.
*   **Route.** `teleport 1 0`, then on foot. The walkthrough's single Lost was a back-attack kill
    near a fire, left of the first rock pile. The pair came next; with the starting pipe, two at
    once took the character from 845 to 235 in one exchange, and the next exchange killed it.
    It respawned at the Mistle. The window stopped there, as the stop rules require: no retry,
    the chest not reached or opened, `replace-chest` never sent.
*   **After**, at the Mistle: Heavy Axe 0 and 0, `WAF_Hammer_B` false. Quit from the game's menu.
    All 190 backed-up files hashed equal to the manifest, from `bt exec` and again from the
    desktop session. The lock, the tunnel and the desktop were released.

Nothing about the award boundary was tested. A later window needs a way to the chest that
avoids the pair: the plan now uses #134's `goto heavy-axe-chest` (see the route above).

### Window 2 (2026-12-28): withheld and persisted

Steam 1.53.93354 with this branch at `61fcfc0` (#134's `goto` included). Offline was seen on the
title at each boot, with the cursor parked. Steam Cloud was off for the game. The fixture was a
disposable copy of `issue9-fresh` (`GameData_Slot0` `9440E768…`). There was no
`archipelago.cfg`. Frida was used only as a passive `ProcessEvent` observer and for memory-only
reads.

*   **Setup.** One `teleport 1 0` from the prologue reached the Entrance Mistle. `task game-test`
    passed 16 of 16 there, with its reload. One `goto heavy-axe-chest` moved the player to
    `(-18105.0, -8727.0, 38390.0)`, beside the chest, untouched before and after. The game showed
    its generic Open prompt. After 8 s the player was still at full HP, with no enemy engaged. Then
    `nearest` read the chest untouched, the Heavy Axe was 0 carried and 0 stored, and
    `WAF_Hammer_B` was false. Only then was `replace-chest 1` sent.
*   **The opening.** One press of the interact key. The observer saw the input release, then
    Opening, then Opened. `OpenImmediate` and `SpawnContents` ran inside the Opened write. The
    contents actor `BP_FieldTriggerItemWithin_C_0` was elected and finished. There was no
    `NotifyItemGet`, `DisplayItemGet` or `RPCServer_GainItem`. The mod logged `chests: withheld
    the game's award of BP_ItemBox2_1139`. The journal logged `ChestOpened … hold_name=State
    hold_value=1 contents=1 article_0=DA_WeaponArticle_Hammer_B … withheld=1`. Continuous capture
    (40 frames, 16 s) shows the animation and the open lid, with no item notice. Afterwards the
    Heavy Axe was 0 and 0, `WAF_Hammer_B` was false, `nearest` read the chest opened, and the
    item hook had seen no gains.
*   **Cost, before any reload.** The guard's one real call took 200 ns. The chest hooks took at
    most 4.9 µs. The queue's longest step was the `ChestOpened` job, at 202.9 µs, within budget.
*   **The way back to a save.** The one allowed return, `teleport 1 0`, was a checkpoint spawn.
    The mod saw no new load: the same first tick and no `SaveLoaded`. The game set
    `IAF_GameSystem_Other_5` and `IAF_Expendables_Recovery_2`, and the player was a new pawn
    (`BP_Player_C_1`). The chest was still Opened in memory, and the Heavy Axe was still 0, 0 and
    false. Resting at the Mistle ran one native `SaveASync`. "Save and Return to Title Screen" ran
    another. The game was then quit from the title.
*   **Cold Continue.** After a fresh start, Offline and Continue, the passive observer saw the
    game restore the chest with one `Server_SetChestState(2)` while it still read Wait
    (`ChestState=0`). That is a direct Wait → Opened, with no Opening and no input. Inside that
    call it ran `OpenImmediate` and `SpawnContents`. It then called `CloseImmediate` on the other
    five Underground chests. A player's opening is different: input, then Wait → Opening → Opened,
    with the spawned contents' release and award inside the Opened write (above). The mod's chest
    hook records an opening, and arms the guard, only from Opening → Opened. So it emitted no
    `ChestOpened` for the restore and armed nothing. In the fresh process nothing named the
    chest anyway. The observer saw no contents election, release, `NotifyItemGet` or
    `RPCServer_GainItem`. The Heavy Axe was still 0 and 0, `WAF_Hammer_B` false, and the item hook
    had seen no gains. This differs from #112's `SpawnContents` withholding, where the chest
    came back Wait, with no `Server_SetChestState` and no `SpawnContents` at load.
*   **One sample of the contents.** About 60 s after the load, from the Entrance Mistle about
    44 m away and without moving the player, one memory read found `BP_ItemBox2_1139`
    `ChestState=2` (Opened) and no live `FieldTriggerItemBase` instance with "Within" in its name.
    That covers only that moment, that distance and that save. It doesn't show that a restored
    chest never leaves a contents actor, for example once the player stands at the chest, nor
    what a release from one would award.
*   **Stopped there.** The plan had expected no `SpawnContents` at load. Since it ran, the window
    took the mismatch as its stop, and the development `give` control was skipped. A second
    chest was deferred.
*   **After.** Quit from the game's menus, then a restore under the lock. All 190 backed-up files
    matched the manifest from `bt exec`, and again from the desktop session. The aside copy matched
    too. The lock, the forward and the desktop were released.

### Window 3 (2026-12-28): stopped at the performance suite

Steam 1.53.93354 with this branch at `fef79a0`, set up as window 2 (Offline seen at each title
with the cursor parked, Steam Cloud off, a disposable `issue9-fresh`, no `archipelago.cfg`, no
Frida). The deployed DLL matched the build's hash. The log resolved 22 declaration groups with no
error and hooked the item chest's input at `0x146A1D6D0`.

*   **Setup.** One `teleport 1 0` from the prologue reached the Entrance Mistle at full health.
*   **`task game-test`: 15 of 16.** The chests suite passed, so the input hook is at RVA
    `0x6A1D6D0` live. The performance suite failed on the first tick: 52.9 ms against its 50 ms
    budget (after the suite's reload: 501445 objects; types 25.2 ms, members 2.3 ms, hooks 25.0
    ms). Earlier windows measured 49.9 and 49.2 ms on other builds. No cause is shown; the budget
    stays. The suite stops at that check, before its idle calls, so it measured nothing of the
    chest input's cost (its timing had no calls).
*   **Stopped there**, as the plan stops at anything unexpected: no `goto`, refusal or `give`.
*   **After.** Quit from the field menu and the title (Offline seen). A restore under the lock: all
    190 files matched the manifest, the aside copy matched, and an independent hash from caprica
    matched too. Steam Cloud stayed off; the lock and the forward were released.

The performance suite now also times the input observer itself, without the game's original:
1000 releases of the item chest's default object, accepted by a replacing rule that names it,
each comparing its names in place (`CallChestInputIdle`), with the rule, the found names and the
hook's state put back afterwards.

### Window 4 (2026-12-28): the refusal and the give

Steam 1.53.93354 with this branch at `91fc7c8`, set up as window 3: Offline seen at each title
with the cursor parked, Steam Cloud off, a disposable `issue9-fresh`, no `archipelago.cfg` (so no
AP room: nothing here exercises the AP layer), no Frida. The deployed DLL matched the build's hash;
22 declaration groups resolved with no error; the input hook was at `0x146A1D6D0`.

*   **Setup.** One `teleport 1 0` reached the Entrance Mistle at full health, the field settled.
    One `goto heavy-axe-chest` stood the player beside the chest, untouched before and after, with
    the game's generic Open prompt; one chest in `nearest`, untouched; Heavy Axe 0 carried and 0
    stored; `WAF_Hammer_B` false; no enemy engaged.
*   **Refusal (`replace-chest 2`, one interact).** The field popup showed the rule's reason, the
    lid stayed shut, and the mod logged `chests: refused the opening of BP_ItemBox2_1139`. Five
    seconds later the chest was still untouched, the Heavy Axe 0 and 0, `WAF_Hammer_B` false, no
    gain; there was no `ChestOpened`, flag write or withheld award, and neither the state hook nor
    the award guard was called. The input observer's real calls, before any reload: 2 (the press
    and the release), mean 1.7 µs, worst 2.5 µs. That interval had one frame over 50 ms (54.3 ms).
*   **Give (`replace-chest 1`, one development `give` of the Heavy Axe).** One added, with the
    game's own `Heavy Axe x 1` notice: 1 carried, 0 stored, `WAF_Hammer_B` true (written by the
    grant). The award guard let its one call through (100 ns). The chest stayed untouched. Then
    `replace-chest 0`.
*   **`task game-test`, last and once: 15 of 16.** The chests suite passed. The performance suite
    failed on the first tick after its reload: 51.6 ms against 50 ms (497419 objects; types 24.6
    ms, members 2.4 ms, hooks 24.3 ms). Windows 3 and 4 are two separate overruns; no cause is
    shown and the budget stays. The suite stops before its idle calls, so the 1000-call chest input
    benchmark gave no result; the 1.7 µs above, over two calls, is the only measured cost.
*   **After.** Quit from the field menu and the title (Offline seen). A restore under the lock: all
    190 files matched the manifest, the aside copy matched, and an independent hash from caprica
    matched. Steam Cloud stayed off; the lock and the forward were released.

No chest was opened in window 4. The AP layer's chest check ran in window 5.

**Observed (window 2):** the guard keeps the vanilla opening and its saved `State`, and withholds
only the award, its flag and its notice. The loaded chest stays Opened. The game restores it by a direct
Wait → Opened that runs `SpawnContents`. That made no observed payout and no new `ChestOpened`,
and the one sample found no contents actor. **Untested:** a second chest's vanilla opening in
the same window (the mod's own grant while a chest is named passed in window 4).

**Portable regression.** The subcase "a restored chest with nothing released arms nothing and
emits nothing" (`tests/cv/pickups_test.cc`) replays the sequence in the fake engine. The chest
is named. It goes straight from Wait to Opened, and nothing is released. The tick's cleanup
reports no armed guard, no `ChestOpened` is emitted after the jobs run, and a later matching
award goes through. With `RecordOpening`'s Opening check removed, the first two checks failed.
The later award passes either way and is only a control. The existing subcase where the restore
releases the contents and awards them inside the call stays as it is. This proves the game layer
makes no new event for a restore. It doesn't prove the end-to-end Archipelago behaviour, which
needs the AP layer's wiring: no check reported for a restore, and nothing given or refused.
The development `give` control while a chest is named passed live in window 4.

### Window 5 (2026-12-28): the generated rooms

Steam 1.53.93354 with this branch at `cc537b1`, the AP layer's own chest check in rooms `c` and
`d` (the plan above), served on caprica's loopback and forwarded to Babylon. Offline was seen at
every title with the cursor parked, Steam Cloud was off, there was no Frida, and the deployed DLL
matched the build's hash at both boots. Each boot resolved 23 declaration groups with no error,
with the input hook at `0x146A1D6D0` and the award guard at `0x1404E3110`. Each room used its own
copy of the fixture's three files, staged as they are and hash-checked.

*   **Gates, both rooms.** The room was generated fresh with the planned mapping. Before the boot
    the server had no checked location and no receipt for either slot. After Continue the log
    read "character bound to slot 1, 0 offline checks merged", `Connected` carried
    `extra_pickups` false, and the session read quiet. One `teleport 1 0` and one `goto
    heavy-axe-chest`: the chest untouched with the generic Open prompt, full health, no enemy
    engaged, Heavy Axe 0 and 0, Awake MJ018 0 and 0, `WAF_Hammer_B` false.
*   **Room `c` (local Awake MJ018), one interact.** The lid opened, and the log read in this order:
    the game's award withheld, `ChestOpened` with `hold_value=1`, "sending check 611002",
    "received 1 items while away", "confirmed check 611002", then the Awake MJ018's `ItemGained`
    three ticks later with the game's `Awake MJ018 x 1` notice. The grant followed the server's
    `ReceivedItems` (index 0, 610000 from 611002, found by slot 1); no cached Found came before it.
    Awake MJ018 went from 0 to 1 and stayed 1 after 35 s, with one gain since the hook: one grant
    and one payout. Heavy Axe stayed 0 and 0, `WAF_Hammer_B` false, and the chest read opened.
*   **Room `d` (outbound), one interact.** The lid opened: the award withheld, `ChestOpened` with
    `hold_value=1`, "sending check 611002" and "confirmed check 611002". The server logged "Vein
    sent Awake MJ018 to Script", and Script's receipts held 610000 from 611002, found by slot 1.
    Vein got nothing: no `ReceivedItems`, no gain or notice, Awake MJ018 0 and 0. Heavy Axe stayed
    0 and 0 and `WAF_Hammer_B` false. After the suite's reload the mod sent 611002 again on its
    reconnect, with no second item to Script.
*   **Real calls, before the suite.** The chest input observer took 2 calls in each room: mean
    1.5 µs, worst 2.6 µs in `c`; mean 1.7 µs, worst 2.6 µs in `d`. The award guard took 2 calls
    (100 ns) in `c` and 1 (200 ns) in `d`. One job step in each room ran over its budget
    (Archipelago pickup check, 2.5 and 3.1 ms), recorded as measured.
*   **`task game-test`, once, last, in `d`: 15 of 16.** The chests suite passed. The performance
    suite failed on the first tick after its reload: 52.5 ms against 50 ms (#89), recorded as
    measured, with no retry and no cause shown. The rare hooks were sampled before that verdict, so
    the benchmark ran this time: the chest input observer took 1000 idle calls at a mean of 182 ns
    (worst 500 ns), and the award guard took 1000 at 19 ns. These are benchmark calls, separate
    from the real calls above.
*   **After.** Each room quit from the field menu and the title (Offline seen). A restore under
    the lock: all 190 files matched the manifest and the aside copy, and an independent hash from
    caprica matched too. Steam Cloud stayed off, the servers and the forward were stopped, and the
    lock was released.

## Open

*   #9 will compare the observed actors more broadly with the census and choose the table keys.
*   The exact serialized hold identity remains M4 work.
*   The call that writes the chest's hold `State` in a vanilla opening.
*   The trigger state of an opened chest. (A closed chest owns only `BindingArea`, and
    `FieldTriggerBase:SetState(Hidden)` closed its `Open` prompt and left `ChestState` alone:
    [Trigger state](pickups.md#trigger-state-95).)
*   Whether a restored chest's load-time `SpawnContents` can leave a contents actor to take,
    beyond window 2's one sample from the Mistle.
*   The five unidentified direct callers of the award body.
*   The award guard is timed as a guard, so a call counts as slow only over 2 ms, not the hooks'
    10 µs. Giving it the hook threshold needs a change to `ue/hook.h`, which #111 also changes
    (follow-up).
