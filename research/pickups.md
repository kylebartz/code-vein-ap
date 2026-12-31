# Ground pickups and hold state

Steam 1.53.93354, measured offline at the Underground Entrance in a backed-up test save,
2026-12-24. #7 follows the actor, the article gain, the hold write and the progress flag.
[locations.md](locations.md#keys) gives #72's independent census.

## Native entry points

| Reflection path | Evidence on Steam 1.53.93354 |
|---|---|
| `/Script/Extensions.FieldTriggerBase:ProcessInputButtonEvent` | Its thunk's virtual call is at `+0xF0` through slot `0x618`. `FieldTriggerItemBase`'s vtable leads to RVA `0x6AF3270`. The ground-item interaction reaches the override with the actor and the inputting character. |
| `/Script/Extensions.ItemComponent:RPCServer_GainItem` | Existing hook from #62. The article, count and component owner match the actor's article, count and inputter on the release tick. |
| `/Script/Extensions.HoldStateComponent:SetBooldata` | The thunk's direct call at `+0xF6` reaches RVA `0x6886D40` through a jump stub. The pickup also calls this body from native code with its `HoldState` component, key, bool and persistence parameter. |
| `/Script/Extensions.AppSaveManager:SetGameProgress` | The progress journal saw first-acquisition article flags through the setter on the gain tick. |

The Steam Dumper-7 SDK lists `EFieldTriggerInputType` as a byte enum with `PressDecide=0`,
`ReleaseDecide=1`, `PressCancel=2`, `ReleaseCancel=3` and `Force=4`. It lists
`EFieldTriggerBindingState` as a byte enum with `Update=0`, `Continue=1` and `Cancel=2`.
The mod checks the values it declares through live reflection at the first tick.

The patterns and match widths are in `src/build/internal/build/signatures.inc`. The member
functions use the existing typed declaration and hook machinery. The bool setter is a direct
native member call, so its thunk pattern resolves the relative call with no vtable lookup.

The native `FieldTriggerBase:HoldStateEvent_OnNotifySave_Implementation` is an empty,
shared return (see [engine.md](engine.md#hooking-a-member-function)). No call to the notification
was seen for the coin. `FieldTriggerItemBase:SavePickupItem` also leads to the component's
setter in the executable. Its body (RVA `0x6AFE720`) checks `bIsHoldStateExec` and passes
`HoldStateFlagName`, true and `HoldStatePersistentFlag` to the setter. The actual coin write
reached the setter during `ProcessFinish` without entering that standalone `SavePickupItem`
body. We observe the common setter. A separate write to the same component for
`bShouldBeVisible` was seen when approaching the item. A trace of `FieldTrigger_Item_C5`
confirmed the native pickup passed the actual `HoldStateFlagName` field by reference. The observer
matches that reference against the field on the component's actor. It uses the actor's copied
field name in the journal.

## Order and identity

Frida trace of the Antique Coin (`FieldTrigger_Item_C11_12`). The ticks below are relative
to that trace's attachment.

| Tick | Calls and reads in order |
|---|---|
| 185 | Input press on the pickup; the actor path was readable and `bGetItem` was false. |
| 196 | Input release on the same actor; `RPCServer_GainItem` for the coin; `SetGameProgress` for `IAF_Expendables_NonEssential_9`. |
| 230 | `ProcessFinish` with `bGetItem` true; the component's bool setter wrote `State=true`, persistent. |

The actor already had its complete path before the press. The path was in package `/Game/Environment/St02_Underpass/Maps/St02_Underpass_GameBP`,
through world `St02_Underpass_GameBP` and level `PersistentLevel` to the actor.
The package basename and actor name match #72's `St02_Underpass_GameBP.FieldTrigger_Item_C11_12`.
The gain receives the player's component and an article, so its arguments alone cannot locate
the trigger. M4 can read the actor at the item input override before the give. The later
hold write is useful for observing the result, and arrives too late for suppression.

`State` was the observed component key on every sampled trigger. #72 found no authored
`HoldStateFlagName` in the item placements. Repeating `State` across actors and repeating an
article symbol across two copies of an article both rule out those strings as placement keys.
This trace followed the setter and its owner. The storage key inside the save remains open.

## Journal run

Four pickups were taken with E after positioning the player beside the actors. The mod logged
one `LocationTaken` each. The level was `St02_Underpass_GameBP` on all four. Each actor, item
and count matched its census row.

| Actor | Census item | Gain tick | Progress result that tick | Hold tick |
|---|---|---:|---|---:|
| `FieldTrigger_Item_C11_12` | Antique Coin ×1 | 2233 | `IAF_Expendables_NonEssential_9` 0 → 1 | 2267 |
| `FieldTrigger_Item_C15` | Dagger ×5 | 2775 | `IAF_Expendables_Support_14` 0 → 1 | 2809 |
| `BP_FieldTriggerItem_Add4` | Awake MJ018 ×1 | 3312 | `IAF_BuildUp_EnhanceBc_1` 0 → 1 | 3346 |
| `FieldTrigger_Item_UC4` | Awake MJ018 ×1 | 3847 | One unchanged setter write and no `FlagSet` | 3881 |

Each hold wrote `State=true` with persistence enabled, 34 ticks after the give. The second
Awake had hold evidence and a gain with no change in article flags. The run found no pickup
with neither hold nor flag evidence. It did not cover a vestige or a weapon.

The game layer matches the release candidate and gain by tick, character, article and count,
then checks the trigger's result bit. Each tick copies at most one matched trigger and one
elected trigger whose release had no matching gain. Extra gain matches are copied in queue
steps. The elected trigger's copied identity can identify a later hold write after the actor
has gone. The observer joins hold evidence by component and flag changes by the gain's tick.
A save unload retires pending results.
The journal retains both tick values. A gain with no hold evidence
can be reported after a 300-tick wait (or immediately when the actor has hold execution disabled).
An observed pickup hold write with the result bit set can also stand alone. These fallbacks are
covered with the fake engine.

The performance suite can call `HoldStateComponent:SetBooldata` with an empty key, false and
no persistence on the class's ownerless default object. The setter checks its state holder
first. On this build the helper at RVA `0x6797690` tests the stored state, then returns false
if the owner is null. Returning false makes the setter skip its write path. The suite checks
for an absent owner through the reflected `ActorComponent:GetOwner` before the idle calls.

## Replay and cost

An early replay checked these additional results against the census after all 12 in-game
suites passed on hot reload.

| Actor | Census item | Gain tick | Progress result that tick | Hold tick |
|---|---|---:|---|---:|
| `FieldTrigger_Item_UC4` | Awake MJ018 ×1 | 1677 | Unchanged setter write | 1711 |
| `FieldTrigger_Item_C10` | Ichor Concentrate ×1 | 2209 | Unchanged setter write | 2243 |
| `FieldTrigger_Item_C3` | Queen Iron ×1 | 2761 | `IAF_BuildUp_EnhanceWeapon_1` 0 → 1 | 2795 |

Each produced one location event with a persistent true hold write. The hook means on that
run were 616 ns on six input calls, 666 ns on three gains, and 842 ns on seven bool writes.
The first tick after reload took 37.4 ms. During the pickup run the queue's longest step was
106.1 µs, tick work averaged 7.8 µs, and there were no additional object-array walks. The
first implementation queued directly from the gain and hold hooks, averaging 6.2 µs and 2.8 µs
respectively. The observers now record into preallocated buffers and let the next tick queue
the work.

Positioning the player from a general `ProcessEvent` callback hit the game's
`GetShadowIndex() == 0` ensure during one intermediate run. Positioning from the engine tick
and taking the items with E completed the replay.

## Reviewed build

After the review fixes, a fresh Offline Continue and hot reload passed all 12 suites.
The hold-setter exercise reached its detour on all 1,000 idle calls and averaged 18 ns.
Both pickup hooks passed the performance suite. The first tick took 38.3 ms.

| Actor | Census item | Gain tick | Progress result that tick | Hold tick |
|---|---|---:|---|---:|
| `FieldTrigger_Item_C11_12` | Antique Coin ×1 | 1143 | `IAF_Expendables_NonEssential_9` 0 → 1 | 1177 |
| `BP_FieldTriggerItem_Add4` | Awake MJ018 ×1 | 1694 | `IAF_BuildUp_EnhanceBc_1` 0 → 1 | 1728 |
| `FieldTrigger_Item_UC4` | Awake MJ018 ×1 | 2250 | Unchanged setter write | 2284 |

This replay produced one event for each pickup, all with `State=true` and persistence enabled.
Over the short sample, input averaged 583 ns (six calls), gains 466 ns (three calls) and
hold writes 1.3 µs (seven calls, one reaching 4.9 µs). The queue's longest step was 134.6 µs.
Tick work averaged 8.2 µs with no additional object-array walks.

## Replay after integrating #8

The rebased build again passed all 12 suites after hot reload. The 1,000 idle calls to the
hold setter averaged 18 ns and were all counted by its detour. The first tick took 39.4 ms.

The larger offline sample recorded one location event per pickup. Each actor, article and
count matched #72 in `St02_Underpass_GameBP`. Each hold wrote persistent `State=true`.

| Actor | Census item | Gain tick | Progress result that tick | Hold tick |
|---|---|---:|---|---:|
| `FieldTrigger_Item_C11_12` | Antique Coin ×1 | 1408 | `IAF_Expendables_NonEssential_9` 0 → 1 | 1442 |
| `FieldTrigger_Item_C15` | Dagger ×5 | 1723 | `IAF_Expendables_Support_14` 0 → 1 | 1757 |
| `BP_FieldTriggerItem_Add4` | Awake MJ018 ×1 | 2031 | `IAF_BuildUp_EnhanceBc_1` 0 → 1 | 2065 |
| `FieldTrigger_Item_UC4` | Awake MJ018 ×1 | 2341 | Unchanged setter write | 2375 |
| `FieldTrigger_Item_C10` | Ichor Concentrate ×1 | 2646 | Unchanged setter write | 2680 |
| `FieldTrigger_Item_C3` | Queen Iron ×1 | 2954 | `IAF_BuildUp_EnhanceWeapon_1` 0 → 1 | 2988 |
| `FieldTrigger_Item_C7` | Venom Cartridge ×3 | 3261 | `IAF_Expendables_Support_15` 0 → 1 | 3295 |
| `FieldTrigger_Item_C8` | Loss Shard (S) ×1 | 3587 | Unchanged setter write | 3621 |
| `BP_FieldTriggerItem_Add2` | Awake MJ018 ×1 | 3890 | Unchanged setter write | 3924 |
| `FieldTrigger_Item_C5` | Chemical Light ×10 | 4195 | `IAF_GameSystem_Milestone_1` 0 → 1 | 4229 |

The real-play observer means were 590 ns for 20 input calls, 470 ns for 10 gains and
735 ns for 20 hold calls, with a 1.0 µs worst hold call. Mean tick work was 8.0 µs,
the longest queue step was 126.1 µs, and there were no additional object-array walks.

## Suite regression and final spot check

Changing the hold setter's expected implementation RVA by one made the live `pickups`
suite fail. Restoring the expectation and hot reloading passed all 12 suites again. Its
1,000 idle hold calls averaged 18 ns, and the first tick took 38.0 ms.

The final replay took the coin and the two Awake placements again. Each produced one
location event, with the persistent hold write 34 ticks after its gain. The second Awake
gave no flag change. Input, gain and hold observer means were 633 ns, 466 ns and 628 ns
respectively, over six, three and seven calls. The queue's longest step was 114.9 µs.

## Award boundary

Steam 1.53.93354, Offline, 2026-12-27. Issue #110 traced where a ground pickup's award happens
and whether that one award can be withheld while the interaction goes on. The fixture was a
disposable copy of #9's fresh prologue save (`GameData_Slot0` SHA-256 `9440E768…`, no
Archipelago binding), moved to the Underground Entrance Mistle with `teleport 1 0`. The mod was
main at `f246f05`, observing only. A local Frida probe hooked `ProcessEvent` and logged the
watched calls with their nesting. Every second it also read `CharacterHelper:GetItemCount`,
`GetItemCountInStorage` and `AppSaveManager:CheckGameProgress("IAF_BuildUp_EnhanceBc_1")`.
Add4 was the target and UC4, the same article, the control.

**Status:** verified live for the boundary, the withheld award and the control. Partial for the
notice and for persistence (below).

### Where the award happens

| ms (probe) | Call, nested as logged |
|---:|---|
| 16712 | `FieldTriggerBase:ProcessInputButtonEvent` on Add4, `InputType=0` (press): no gain inside |
| 16862 | `ProcessInputButtonEvent` on Add4, `InputType=1` (`ReleaseDecide`) |
| 16862 | inside it: `ItemComponent:RPCServer_GainItem` on the player's `Item`, Add4's article ×1 |
| 16919 | inside the gain: `RPCClient_GainItem`, then `Multicast_AddArticleToInventory` |
| 16920 | inside the multicast: `BP_FieldIndicatorUIComponent_C:NotifyItemGet` (the notice) |
| 16922 | the release returns; `WDT_FieldTriggerMenu_C:OnClose` |
| 17435 | `FieldTriggerBase:ProcessFinish`, then `OnDefeated` on Add4 |

The game therefore gives the article, and requests its notice, synchronously inside the release
call on the placed actor, on the game thread. The actor and its path are known at that point
(see [Order and identity](#order-and-identity)). The `ProcessEvent` backtrace of the gain, innermost
first, was the same at Add4 and UC4: `+0x84F6BD7 +0x630916E +0x5FB65D4 +0x6473180 +0x7463C5A
+0x5FF97A3 +0x4E3283 +0x6AF39DB`, a frame outside the image, then `+0x849D9F6`. `+0x6AF39DB` lies
inside the item input override (RVA `0x6AF3270`). `+0x849D9F6` is the return address at `+0xF6`
in its thunk, after the virtual call at `+0xF0` (slot `0x618`). The frames between them were not
resolved to names.

### The probe's withholding

For the one `RPCServer_GainItem` call nested inside Add4's own `ProcessInputButtonEvent`, the probe
wrote a null `ItemArticle` and `ItemCount` 0 into the call's parameters before the implementation
ran. Every other gain was left as it was. This is a research mechanism, not a production hook.
Its counts:

| Read | Before (S0) | After Add4's finish (S1) |
|---|---|---|
| Awake MJ018 carried / stored (probe and host `inventory`) | 0 / 0 | 0 / 0 |
| `IAF_BuildUp_EnhanceBc_1` (`CheckGameProgress`) | false | false |
| Add4 `bGetItem` / `bHidden` | false / false | true / true |

What still ran: the prompt closed, `ProcessFinish` and `OnDefeated` followed 573 ms after the
release, and the item's sparkle went away (screenshot). The game requested `RPCClient_GainItem` and
the multicast with the null article. The mod logged no `ItemGained` and no article flag. Its
journal reported `LocationTaken` for Add4 from the hold write alone. That line has `gained=0`,
`flags=""` and the persistent `State=true` (`hold_value=1 hold_persistent=1`). Its single tick is
the evidence tick, so it does not show the gap from the release. `count=1` on that line is the
placement's census count, not anything added.

**Notice: partial.** `NotifyItemGet` still ran inside the multicast with `Item=null`, `Count=0`
and `CallFunc_NotifyItemGet_Result=true`. A screenshot taken shortly after the press showed no
notice. Screenshots were not continuous, so a short or empty notice is not ruled out.

### Control, unrelated grant and saved state

| Step | Result |
|---|---|
| UC4 after Add4, probe observing only | The same nesting and backtrace. `NotifyItemGet` had the article ×1. Carried 0 → 1 and the flag false → true. The journal logged `ItemGained` count 1, `FlagSet` in the gain's tick 15421 and a persistent hold at 15453 |
| Development `give` of the same article afterwards | `added 1 of 1`, carried 1 → 2. The journal logged `ItemGained`, and the flag write was unchanged |
| Native save (`AppSaveManager:Save`, slot 0) | `GameData_Slot0` was rewritten at 13:14:12 with Add4 and UC4 taken, the carried count at 2 and the flag set in memory |

**Interrupted, not tested:** the return to the title, cold Continue and revisits of Add4 and UC4.
After the save, an enemy near UC4 killed the player while the menu was open (`PlayerDied` at tick
20169), and the respawn wrote two consumable flags. The run stopped there under its rule for
unexpected state. Whether the saved hold and counts survive a cold Continue, and whether Add4
stays gone on a revisit, belongs to #111.

### Vanilla reference

A first attempt took Add4 without withholding. A bug in the probe threw before arming: an
assignment to Frida's read-only `this.depth`. Before the pickup, carried 0, stored 0 and the flag
false. After it, carried 1, stored 0 and the flag true. The journal had `ItemGained` count 1 and
`FlagSet IAF_BuildUp_EnhanceBc_1` in the gain's tick 13556, and the persistent hold at 13590,
34 ticks later. That pickup was never saved: the slot's file hashes were unchanged afterwards. The
retake used a freshly staged copy of the same fixture.

Reads of the actor's `bGetItem` and `bHidden` changed at random from about 13 s after
`ProcessFinish`, identically in the vanilla run. The actor had been destroyed and its memory
reused. Those reads are not game state.

After the run the game was quit from its own menu, and the game and Frida processes were checked
stopped. The parked original saves, the configuration, the deployment, `winmm.log` and
`deployed.json` were then put back. All 183 backed-up files hashed equal to the manifest taken
before the run, and no `.cfg` was present. The disposable saves from the run were kept aside.
Logs, screenshots and the probe stay in the developer's ignored `local/`.

### Production hook

Issue #111 built the proposal: see [Ground replacement](#ground-replacement). Calling the original
with the null article, rather than skipping it, keeps the client RPC and the multicast running as
they did here.

## Ground replacement

Issue #111 replaces the award of Add4, UC4 and the locker Coin (when the room enables
`extra_pickups`) at the release found in [Award boundary](#award-boundary).

**Status:** verified live for an outbound Add4 replaced offline on an unbound character, with
its item sent once after a hot reload and a reconnect, a native save and a cold Continue that sent
no second item, and an unrelated vanilla pickup; the Coin refused while `extra_pickups` was
unknown, with its notice shown once over the prompt in two of three runs (the first's empty box is
unexplained; [Notice runs](#notice-runs)). In the [acceptance run](#acceptance-run) the refused
Coin stayed untouched across a native save and a cold Continue, and an enabled Coin taken offline
with cached settings gave its own `Found` Antique Coin once, reported once on the reconnect and
gave nothing more after a hot reload, a native save and a cold Continue. A
[disabled Coin](#disabled-coin-run) stayed vanilla: the game's +1 with no check or item. Not verified
live: the game's own notice for that pickup, UC4, the rig's Add4, a revisit, the `Found` reward's
feedback, a cancelled pickup and a busy session (see [Gaps](#gaps-after-the-steam-run)).

### Design

Each tick the AP layer publishes one rule per placement: keep the vanilla award, replace it, or
refuse the pickup with a reason. A save load, an unload, a new game and a reload clear the rules.
A rule names its placement by the actor's name and its level's, as `LocationTaken` does, matched
against the engine's names as described under **Since the run** below.
The existing `FieldTriggerItemBase:ProcessInputButtonEvent` detour reads the rule for the actor it
was called on, for `ReleaseDecide` and `Force`:

*   **Replace:** while a release's original runs, the one `RPCServer_GainItem` nested in it gets
    a null article and count 0, the probe's tested rewrite. A `Force` becomes `ReleaseCancel`.
    The finish, the hide and the persistent hold still run. The check is reported from the
    persistent hold, as before.
*   **Refuse:** the input becomes `ReleaseCancel`, and a queued job shows the reason in the field
    popup (`ShowPopupMessage`, 3 s) once, on the next tick, while the prompt is still up. The
    popup's answer is always false ([native-ui](native-ui.md#the-field-huds-native-surfaces)), so
    there is nothing to retry on.
*   **Vanilla:** the arguments are left as they are.

The rule for a placement, in order:

| Condition | Award |
|---|---|
| No `archipelago.cfg` | vanilla |
| No character attached: the load read the save and found no binding | vanilla |
| No character attached for any other reason (failed, delayed or blocked attachment, Online) | refused: can't record |
| The character belongs to another kind of room | refused: other room |
| The room has no check at this placement (the rig's UC4 and Coin, a disabled Coin) | vanilla |
| Coin while the room's `extra_pickups` is unknown | refused: settings unknown |
| The check log can't be read or validated, a snapshot is blocked, or a report waits | refused: can't record |
| Otherwise | replaced |

A refusal names no item. Online with the config, no character attaches, so all three placements are
refused. A refused placement's `Force` is cancelled as its release is. Whether the game sends
`Force` to a ground item, and where it awards, was not seen live, so a replaced placement's `Force`
is cancelled too rather than trusting its gain to be the one withheld; the portable test checks only
the input the game is given.

**Not covered by a portable test:** the refusal while the unbound check log can't be read, and
the refusal's popup. The fakes have no way to make that log unreadable and have no field HUD, so
only the code covers them. The release benchmark runs only in the game's performance suite.

### Ground rule capacity

The [Underground catalog](checks-rcu.md#underground-catalog-124) has 27 ground checks
including the Coin. The input rule table holds all 27. The preview still publishes only
three and the release hook scans the published span. The level and actor name cache
shared with chests retains ten slots. An uncached name still compares in place even
when the cache is full. The four refusal reasons share their texts across placements.

Portable tests publish 27 rules with the Coin last. With four slots, its rule was lost
and the game gave its award. With 27 the hook withholds that award, leaves the neighbor
in another level alone, or cancels a refused release. A shorter list removes the old
tail. This tests capacity only. Before enabling all placements, measure the longest
release path with cold and full name caches on Steam. The benchmark still covers three.

**Steam regression with three published rules (#124).** On December 30, 2026
(Babylon local time), Steam 1.53.93354 ran the development DLL from `508cc19`
(SHA-256 `a13eb56531dc06ef234df49178cc8908f872fedde3d7b7732e87b37217578030`).
The test fixture corrections in `2c0d316` produced the same DLL. Offline, disposable
character T joined seed `85606265051996587371` as Vein. At the Underground Entrance
Mistle, `task game-test` passed all 16 suites across one reload. Both generations
resolved 31 groups without errors. First ticks took 40.8 ms and 33.3 ms.

The suite exercised each idle input path 1,000 times. The earlier
[chest send trial](pickup-ui.md#native-chest-send-on-steam) used another room.
These are observer means in ns, with the same three-rule workload.

| Build | Release | Refusal, names compared in place | Refusal, cached names |
|---|---:|---:|---:|
| `992683c` | 397 | 426 | 281 |
| `508cc19` | 437 | 436 | 287 |

One release took 37.5 µs. With commands and suites included, the worst queue tick
was 219.9 ms and 28 ticks carried work. The longest job step took 3.9 ms (character
save hooks). Settled tick work averaged 25.7 µs before the suite and 25.8 µs after
reload. The longest settled job steps were 97.3 µs and 104.7 µs. During initial
connection the longest Archipelago events step took 8.0 ms. This quiet room did
not exercise deferred goal notices, an Online load or setting a partner aside.

### Steam run

Steam 1.53.93354, Offline, 2026-12-27. The DLL was the cross development build of `7e0c200`
(`code-vein-ap.dll` SHA-256 `19D0C7AA…6EAE7C`), and its hash was checked on the deployed copy.
At load, 20 declaration groups resolved with 0 errors, `ReleaseCancel` among them. The room was
the [generated room](ap-test-rig.md#generated-rooms) B (`extra_pickups` true), slot Vein. In this
room Add4 (611000) holds Script's Juggernaut Sledgehammer. The save was a disposable copy of an
unbound Underground Entrance fixture, moved there with `teleport 1 0`. A passive `ProcessEvent`
observer logged the watched calls. It made no game calls.

**Route, and what was assisted.** From the Mistle the start area is closed on foot. The
one-sided push door `BP_SingleDoor_Push_Parent_St02_01_9` fired `OnDefeated` but never opened.
It did the same with the mod unloaded, which rules out the active hook only. Add4, UC4 and the
Coin are all behind it. The only access to the placements was therefore assisted: a one-shot
Frida script, run on the game thread from the engine tick, found exactly one
`BP_FieldTriggerItem_Add4` and one player. It called `K2_SetActorLocation` once, moving the player
from (-17949, -5166, 38368) to Add4's point (-14328, -3373, 38370). It then detached. It pressed
no keys and changed no story or door state. The approach and the interaction after it were
ordinary input.

**Unrelated control.** C12's Loss Shard (S), taken disconnected after a cold start: `InputType` 0,
then 1. One gain of `ReplaceExp_1` ×1 and one `NotifyItemGet` with the item followed, and the
notice "Loss Shard (S) x1" showed. Then `ProcessFinish` and `OnDefeated` ran. The journal had
`LocationTaken` and no check.

**Add4, replaced offline.** It was taken disconnected, before the forward to the room was up:

| Tick (observer) | Call |
|---:|---|
| 5829 | `ProcessInputButtonEvent` on Add4, `InputType=0` |
| 5995 | `ProcessInputButtonEvent`, `InputType=1`, and inside it `RPCServer_GainItem` `EnhanceBc_1` ×1 |
| 5995 | inside it `RPCClient_GainItem` with `ItemArticle=null`, `ItemCount=0`, then the multicast |
| 5997 | `NotifyItemGet` with `Item=null`, `Count=0`, returning true |
| 5999 | the release returns; the menu closes |
| 6565 | `ProcessFinish`, then `OnDefeated` on Add4 |

The pickup animation played. Screenshots during and after it showed no notice. The mod logged
`pickups: withheld the game's award of BP_FieldTriggerItem_Add4`, then `PickupEvidence` and
`LocationTaken` (`gained=0`, persistent hold) 34 ticks later. Next came `Archipelago: check
611000 queued for this unbound character`. The Awake MJ018 count was 0 carried and 0 stored,
before and after.

**Unbound, then bound.** The character on this save was unbound. A connection earlier in the
window had bound it, but no native save followed, so the save on disk still held the unbound
snapshot (`restored slot 1 (106 bytes)`). The check therefore went to the unbound log, not to the
bound offline queue (#109 covered that path). In order:

1.  A death saved the character, unbound, with the check pending.
2.  `bt mod reload`, with the check pending: the binding restored (106 bytes).
3.  The forward came up: `character bound to slot 1, 1 offline checks merged`, then `confirmed
    check 611000`.
4.  A rest at the Mistle saved the bound character (the snapshot is now 128 bytes).
5.  `task game-test` passed 16 of 16 suites, including its reload.
6.  An in-game quit, then a cold start, Offline and Continue: `restored slot 1 (128 bytes)` and
    `connected as slot 1`. Awake MJ018 was still 0 and 0.

The server's transcript counts the first `LocationChecks [611000]` and the item separately from
the resends. That first check, after the merge, made the server's only `ItemSend` in the whole
transcript ("Vein sent Juggernaut Sledgehammer to Script") and its `RoomUpdate` with 611000. Two
later connections, the reload suite's and the cold Continue's, each sent `LocationChecks
[611000]` again. Their `Connected` already listed 611000 as checked, and neither made an
`ItemSend`.

**Cost**, from `task host -- perf` after the death: each observer's real calls, mean and worst
call. The budget is a 1 µs mean per observer ([performance](../docs/standards/performance.md));
10 µs is only the slow-call threshold:

| Hook | Calls | Mean | Worst |
|---|---:|---:|---:|
| `FieldTriggerItemBase:ProcessInputButtonEvent` | 4 | 1.9 µs | 3.9 µs |
| `ItemComponent:RPCServer_GainItem` | 2 | 350 ns | 400 ns |
| `HoldStateComponent:SetBooldata` | 8 | 737 ns | 1.0 µs |
| `AppSaveManager:SetGameProgress` | 256 | 216 ns | 3.1 µs |
| `AIDataManager:OnPlayerDeath` | 1 | 4.8 µs | 4.8 µs |

The four inputs and two gains are C12's and Add4's: a press and a release each. **The input
observer was over its budget.** Its 1.9 µs mean, against about 600 ns before #111
([Replay after integrating #8](#replay-after-integrating-8)), came from the two releases. With the
character attached, randomized rules were in place, and each release copied the actor's and the
level's names into new strings to compare them. The performance suite didn't see it: its 1000
input calls were idle cancels, which return before any rule is read, and they diluted the hook's
mean to 23 ns. Tick work was 25554 ticks, mean 18.5 µs. The worst was 56.1 ms, which is the
load's first tick (51.5 ms, over its 50 ms budget; #89). The queue's worst tick was 4.5 ms.
Three of its steps, the character save hooks, were over their budget.

**Since the run** (not yet measured in the game): a release compares the engine's names in place
(`ue::NameIs`: the name pool's entry, its number as the `_<n>` suffix, and the level's name),
stopping at the first difference, with no copy. A text found once since the load is kept with its
engine name, so later releases compare two integers for it. A name that can't be read while a
placement is randomized refuses the pickup, with no notice, rather than leaving it vanilla. The
performance suite no longer makes idle cancel calls on the input hook. In their place it times
1000 runs of the input observer, without the game's original, against three randomized
placements in the item's own level that compare to the end of its name. That timing is judged
against the 1 µs mean as its own hook, and the input hook's real calls are judged only on their
own.

### Second Steam run

**Status:** one bounded window, 2026-12-28, Steam 1.53.93354, Offline (no Online Mode label at
either title), the mod built from `c97c4cf` (`code-vein-ap.dll` SHA-256 `39BC98E8…0D89E`). It
stopped after the refusal because the notice did not show.

*   **Fixture.** A hash-checked copy (9 files) of the save the first run left: seed
    `30521352773226340354`, slot 1 `Vein`, 611000 checked and confirmed, 611004 not, no item
    received. Room B was served from the same seed and mapping; no forward was opened, so the
    mod never connected and `extra_pickups` stayed unknown. Antique Coin: 0 carried, 0 stored.
*   **Placement.** One game-thread placement from the engine tick, as in the first run: exactly
    one `FieldTrigger_Item_C11_12` and one `BP_Player_C_0`, moved from (-15841, -4969) to
    (-15899, -3923, 38391), then detached. The vanilla `Pick Up` prompt showed; full health.
*   **Refusal.** One E press. The observer saw `ProcessInputButtonEvent` with input 0, then 1
    (it reads the arguments before the detour rewrites them), and no `RPCServer_GainItem`,
    `ProcessFinish` or `OnDefeated`. The prompt closed and a new one opened about 4 ms later. The
    mod logged `refused the pickup of FieldTrigger_Item_C11_12`. Antique Coin stayed 0 and 0, the
    gain hook counted no item, and the save folder hashed equal to the copy before and after the
    game was quit: no check, no save.
*   **Notice: not shown.** The job called `ShowPopupMessage` on 300 ticks, each answered false,
    then logged that the popup refused it. The screenshots show the popup's box, empty, above
    the prompt. The answer is always false ([native-ui](native-ui.md#the-field-huds-native-surfaces)),
    so the retries were the fault: each call replayed the box's opening animation. Whether one
    call shows its text above the prompt is not verified. After Esc, the field menu showed the
    game's own `You acquired a new voiced phrase.` in the same box.
*   **Cost before any reload.** The input hook's observer: 2 calls (the press and the refused
    release, the first after the load), mean 1.4 µs, worst 2.3 µs, over the 1 µs mean. The
    hold-state hook: 1 call, 800 ns. The benchmark's timing counted nothing: the performance
    suite was not run in this window.

Not run: the save and cold Continue, the second placement, the local `Found`, the replay and the
suites. Everything was put back and hash-checked as after the first run (190 files).

**Since the second run:** the notice is shown once, on the tick after the release, and a failure to
call it is logged; nothing retries ([Notice runs](#notice-runs)). The benchmark that times the
refused release ran in the game in the [acceptance run](#acceptance-run). It times the third rule,
now named as the item's own default object: 1000 runs with the found names cleared before each, so
every name is compared in place as on the first release after a load, and 1000 with the names found.
Each is judged against the 1 µs mean as its own hook. A cleared list doesn't make the processor's
caches cold, so the real first release's cost still comes only from real releases. The benchmark
puts back the rules, the found names and the hook's state.

### Notice runs

**Status:** three bounded windows, 2026-12-28, Steam 1.53.93354, Offline, each on a hash-checked
copy of the second run's fixture (`extra_pickups` unknown, Antique Coin 0 and 0) with one E press
at `FieldTrigger_Item_C11_12`. Every press was refused with no gain, and the Coin stayed untouched.
The text showed over the prompt in E and F. D's empty box is unexplained: the cause is not
confirmed.

*   **D** (`3f2e78c`: the single call; Frida's engine-tick placement; an observer on
    `ProcessEvent`). The prompt closed and reopened 5 ms apart. One `ShowPopupMessage` (3 s, with
    sound) followed 12 ms later and answered false, with no failure logged. About 1 s after the
    press the screenshots showed a full-width box with no glyphs, gone 3 to 4 s later.
    *   The box's width fits the 93-character settings reason, so the text reached the widget.
    *   The widget's bytecode (below) fits a hide after the show. No caller of the hide was found
        in Blueprint or in the mod, and the observer did not watch the hide's name.
    *   Real cost: the input hook's observer, 2 calls, mean 1.8 µs, worst 3.1 µs, none over 10 µs.
        The notice job's step took 647 µs.
*   **E** (`b4178b2`, rebased on #134: placed by `goto coin`; a passive probe that only read the
    message widget at every `ProcessEvent`).
    *   One show of the same text. The widget kept that text until its timer ended at 3.39 s and
        then closed as usual, with no hide and no second show.
    *   A screenshot 0.6 s after the press showed the whole sentence.
    *   The probe slowed the sequence: the prompt reopened in 181 ms against D's 5 ms. So E
        doesn't rule out a cause that depends on that timing.
*   **F** (`b4178b2`, no Frida and no probe: `goto coin`).
    *   Screenshots were timed by their file names against the refusal's log line, on the same
        clock.
    *   The four taken between 0.5 and 2.8 s after the refusal (at about 0.6, 1.3, 2.0 and 2.7 s,
        about 0.7 s apart) all showed the full sentence. The box was gone by 3.45 s.
    *   An earlier frame at 0.34 s, during the text's fade-in, showed the box without text; the
        next, at 0.38 s, showed the text.
    *   One sampled run at native speed: D was not reproduced.
*   **The widget** (`WDT_Message` bytecode, static). `SetMessageText` with a time of 0 or more
    sets the text, shows the widget, starts the timer and plays `MessageWindowIn`: the box's
    width scales from 0.49 to 1 in 0.25 s, and the text's alpha from 0 to 1 in 0.3 s. With a
    negative time (`HidePopupMessage`) it plays `MessageWindowOut`, which fades only the text.
    The widget collapses after `Out` only once the timer handle is invalid. So a hide before the
    timer ends leaves an empty box until the timer does, which is what D showed.

Each window was put back and hash-checked (190 files, and a separate check in E and F). E's and
F's timings are not cost evidence: E ran under the probe, and F measured nothing.

### Acceptance run

**Status:** one bounded window (G), 2026-12-28, Steam 1.53.93354, Offline at every title, the mod
built from `dde8262` with game-mod-libs `5aa6765` (`code-vein-ap.dll` SHA-256 `2E053CCF…DD88E0`).
Every case passed. Movement was `goto coin` and `teleport 1 0` to the Underground Entrance Mistle;
neither loaded a save (no `SaveLoaded`) or changed the inventory.

*   **Fixture.** A hash-checked copy of the second run's fixture (`extra_pickups` unknown, Antique
    Coin 0 and 0). F's own post-exit save was identical to it, so it held no post-refusal state.
*   **Refusal across a native save.** One E, refused; then `teleport 1 0` and a rest at the Mistle.
    `GameData_Slot1v011.sav` changed with the mod's save line, after the refusal. After a cold
    Continue the trigger was untouched at 1049 cm and the Coin 0 and 0.
*   **Settings resolved, no press.** Room B served fresh from the same seed; the forward opened
    only now. The connect resent the save's own 611000 (Add4's, Script's item 610002): setup, not
    the Coin. The slot data said `extra_pickups` true and the cached mapping gained 611004 → 610003,
    the Antique Coin, for Vein.
*   **Enabled Coin, cached offline `Found`.** The forward was closed (the mod logged the
    disconnect), the session was quiet, and E was pressed once at the untouched trigger behind the
    generic `Pick Up` prompt. In order: the game's award withheld; the location taken with
    `gained=0` and a persistent hold; 611004 queued for the reconnect; the `Found` 610003 given;
    one `ItemGained`. Antique Coin: 1 carried, 0 stored (+1). The trigger then no longer appeared in
    `nearest`: absent, which by itself doesn't show it was collected; the hold, the check and the
    count do.
*   **Reconnect.** The server checked 611004 and sent 610003 once; the mod confirmed the check and
    absorbed the item already given: no second gain.
*   **Hot reload and cold Continue** (game-mod-libs `5aa6765`). A reload while connected and quiet
    removed the 13 hooks and reconnected 16 ms after the new first tick (about 48 ms). After a
    `teleport 1 0`, a rest (`GameData` changed, with the save line) and a cold Continue, the session
    reconnected 16 ms after the load. Each time the server resent the received item and the mod
    gave nothing; the Coin stayed at 1 and 0.
*   **The room's record.** Checked: 611000 and 611004. Two item sends, one each. Five incoming
    `LocationChecks`: one `[611000]` at the setup and four `[611000, 611004]` (the reconnect, which
    checked 611004, then the hot reload, the cold Continue and the suites' reload, resends that
    changed nothing).
*   **Benchmark against real cost.** `task game-test` ran once, last: 16 of 16 suites. Benchmark
    (1000 runs each): refusals with names compared in place, mean 409 ns, worst 500 ns; with names
    found, 264 ns and 300 ns; releases against randomized rules, 395 ns and 1.6 µs. Real calls:
    the input hook's observer counted one after the suites' reload, 2.7 µs, not attributed to a
    press; the window's real releases weren't timed. Real samples this small are reported, not
    judged: the 1 µs mean is judged on 1000 calls. Since the run the benchmark calls the hook's own
    conversions and write-back around the observers (still without the original), as the real
    detour does; it ran in the [disabled Coin run](#disabled-coin-run). Also measured during the
    suites: frames worst 222.9 ms (2 over 50 ms), the queue's longest job step 3.7 ms (character
    save hooks, 1 over its budget), the load's first tick 47.5 ms.

Everything was put back and hash-checked (190 files, from the shell and the desktop session).

### Disabled Coin run

**Status:** one bounded window (H), 2026-12-28, Steam 1.53.93354, Offline at every title, the mod
built from `b457b45` with game-mod-libs `5aa6765` (`code-vein-ap.dll` SHA-256 `14981B09…DADA65`).
The press passed; the game's notice wasn't seen.

*   **Fixture.** A copy of the unbound disposable character (save ID `91a31d3fc6f9d391`) that #109
    and the first Steam run used, from a backup taken before that run started, hash-checked against
    a second identical backup. Its own earlier backup was gone; this one is a current baseline, not
    proof of its history.
*   **Room.** Generated room A served fresh (seed `60093394692345760402`), `extra_pickups` false,
    so the Coin has no location in it. Before any input: bound afresh to slot 1 with 0 offline checks
    merged, no checked location and no item received, the session quiet.
*   **Disabled Coin.** One `teleport 1 0` (the save starts in the prologue), one `goto coin`, the
    trigger untouched, the generic `Pick Up` prompt, one E. The game's own award: one `ItemGained`,
    the location taken with `gained=1` and a persistent hold, Antique Coin 0 and 0 → 1 and 0. No
    withheld, refused or `Found` line and no check sent. The server logged nothing after the press;
    over the whole room no `LocationChecks`, no item received or sent, and the checked set stayed
    empty on both connects (the second was the suites' reload).
*   **Notice not seen.** A screenshot about 2 s after the press showed a small framed icon and the
    next one, about 15 s later, nothing. Whether the game's own pickup notice showed is unobserved;
    there was no second press.
*   **Real cost, before the suites.** The input hook's two real calls (the press and the release):
    mean 7.6 µs, one of them 12.7 µs. Two calls are reported, not judged. The load's first tick was
    55.1 ms, over its 50 ms budget (#89), and the queue's longest job step 9.3 ms (Archipelago
    events, 3 over its budget).
*   **Benchmark and suites.** `task game-test` ran once, last: 16 of 16. The benchmark now goes
    through the hook's conversions and write-back (1000 runs each): releases against randomized
    rules, mean 391 ns, worst 1.7 µs; refusals with names compared in place, 420 ns and 900 ns;
    with names found, 273 ns and 3.4 µs: each within the 1 µs mean. After the suites' reload: one
    real input call, 2.9 µs; first tick 47.2 ms; the queue's longest step 3.5 ms (character save
    hooks, 1 over). No cause is assumed for the real calls' cost.

Everything was put back and hash-checked (190 files, from the shell and the desktop session).

### Gaps after the Steam run

The change for #111 is partial: the issue stays open for the live checks below. Each was planned and
not run. The character died walking from Add4 toward the Coin and respawned in the closed start
area, and the window allowed no second placement.

*   The Coin's refusal, its native save and its offline `Found` and report were seen
    ([Notice runs](#notice-runs), [Acceptance run](#acceptance-run)); D's empty box is
    unexplained. Not seen: the `Found` reward's feedback on screen, and a pickup cancelled before
    its release.
*   A disabled Coin stayed vanilla ([Disabled Coin run](#disabled-coin-run)); the game's own
    notice for it was not seen.
*   UC4 (611001), a revisit of Add4, and the rig's Add4 control (591001; 611000 in a generated
    room).
*   The cold load's first tick over its 50 ms budget in two runs: 51.5 ms in the
    [Steam run](#steam-run) and 55.1 ms in the [disabled Coin run](#disabled-coin-run). It is
    #89's, with no cause assumed.
*   A busy session (#117's joint review): the guards hold a busy session's report until it is
    quiet, but the ground rules don't consult it, so a busy session can still take a replaced item
    and keep its evidence. The acceptance run had no busy session.
*   A real inbound delivery and a `give`'s feedback with replacement active.

`NotifyItemGet` with null ×0 showed nothing on the screenshots taken. They were not continuous,
as in #110.

After the run the game was quit from its own menu and the title, and the game and Frida processes
were checked stopped. The parked saves, configuration, deployment, `winmm.log` and
`deployed.json` were put back: all 190 files hashed equal to the manifest taken before the run,
as did the copy set aside, and no `.cfg` was left. Logs, screenshots and the scripts stay in the
developer's ignored `local/`.

## Trigger state (#95)

A remotely collected placement still shows its item and `Pick Up` (or a closed chest with
`Open`) until the player takes it ([Remote checks](ap-test-rig.md#remote-checks)). The native
trigger state is the candidate for removing the prompt without touching what the game saves.

**Static** (Steam 1.53.93354, disassembly; the kismet of `BP_FieldTriggerItemBase`,
`BP_FieldTriggerItem`, `BP_ItemChestBase` and `BP_ItemBox` adds nothing here):

*   `/Script/Extensions.FieldTriggerBase:SetState(InState)`, of type `EFieldTriggerState`
    (`Hidden` 0, `Active` 1), is one implementation for items and chests. It writes
    `FieldTriggerBase.State`. For every owned `ShapeComponent` that isn't pending kill, it calls
    `SetCollisionProfileName`: `NoCollision` for Hidden, `OverlapAllDynamic` for Active. It
    touches no hold component, no save and no mesh.
*   `FieldTriggerBase:ActivateAndUpdateOverlaps()` is `SetState(Active)` followed by a second
    walk of the owned components, presumably their overlaps.
*   The item's `InitState` reads `HoldStateComponent:GetBooldata(HoldStateFlagName)`. When that
    is true and `bIsHoldStateExec` is set, it destroys the actor. So the hold is not a way to
    hide an item.
*   `IsActionButtonActive` doesn't read `State`. `OnBasicBoolIsTrue` and `OnBasicBoolIsFalse` are
    empty.

**Live, one window** (Steam 1.53.93354, Offline). Setup:

*   the disposable T clone of #111's unbound save, with no `archipelago.cfg`, no server, no hot
    reload and no input to the trigger;
*   `teleport 1 0`, then `goto coin`;
*   one Frida attach of a read-and-restore probe (`local/remote-checks/trigger_state.js`). It
    finds `FieldTrigger_Item_C11_12` on the game thread, checks its class, owner, single
    `BindingArea` shape and state, and waits for the prompt.

**Result**: verified live on Steam 1.53.93354, in that one window, on the Coin
(`BP_FieldTriggerItem_C`).

*   **Write.** `SetState(Hidden)` read back as `State` 0, the shape `NoCollision`,
    `IsOverlappingActor` false, and `CharacterHelper:GetTargetFieldTrigger` no longer this
    trigger. It left `bHidden`, `bGetItem` and the hold (`State`, false) unchanged.
*   **Burst capture.** The open `Pick Up` prompt was on every frame up to the write. It was gone
    on the eleven frames of the 4 s that followed (0.4 s apart), and the item stayed visible.
*   **Restore.** `ActivateAndUpdateOverlaps()` read back `State` 1, `OverlapAllDynamic` and an
    overlap. The trigger was elected again: the target's `OnElected`, then
    `WDT_FieldTriggerMenu_C:OnOpen`, 6 ms later. The prompt was back on the next frame, and the
    game log created its `Decide` key style as at the first prompt.
*   **Afterwards.** The final state equalled the first. The Coin was still untouched (`nearest`),
    and the T save files kept their hashes until the exit.

**Not shown:**

*   How the open prompt was closed. No menu event went through `ProcessEvent` at the write;
    calls nested inside the probe's own call aren't seen.
*   That input is refused while Hidden. No input was sent.
*   Why the camera turned from the ground to a wall between burst frames 24 and 32, during the
    attach's read-only search and about 18 s before the write, or why the cursor, parked at
    (3700, 200), read (5, 1473) afterwards. Not chased. The prompt stayed up through it, and
    every gate passed after it.
*   The prompt's state after a level reload: the probe restored the trigger itself.

Evidence is private, in the worktree's ignored `local/remote-checks/`:

*   `static.md` and `triggers.txt`;
*   the probe and its bundle;
*   `live/run/`: `frida.log`, the burst frames f68–f96 and samples from f00 to f56, the host log,
    the manifests and the restore log.

Restoration after the normal quit:

*   190 of 190 entries, diff 0, checked from both channels;
*   Steam Cloud off for 678960;
*   the lock released.

**Chest, a second window** (same build, T clone, setup and safeguards; `goto heavy-axe-chest`,
no movement after it). One attach of the same probe adapted to a chest
(`local/remote-checks/chest/chest_state.js`). It found `St02_Underpass_GameBP.BP_ItemBox2_1139`
(`BP_ItemBox_C`) on the game thread. It would have stopped before the write on any shape other
than `BindingArea` and on any chest event (`Server_SetChestState`, `OpenImmediate`,
`CloseImmediate`, `SpawnContents`, `Multicast_InitState`) or input event.

*   **Shapes.** The chest owns one `ShapeComponent`: `BindingArea`, a `BoxComponent` with
    `OverlapAllDynamic`.
*   **Write.** `SetState(Hidden)` read back as `State` 0, `NoCollision`, no overlap, and not the
    elected trigger. `ChestState` stayed `Wait` (0), and the hold and `bHidden` were unchanged.
    No chest event fired.
*   **Burst capture.** The open `Open` prompt was on the frames before the write. It was gone on
    the ten frames of the 4 s that followed (0.4 s apart), and the chest stayed closed.
*   **Restore.** `ActivateAndUpdateOverlaps()` read back `State` 1, `OverlapAllDynamic` and an
    overlap; `OnElected`, then `WDT_FieldTriggerMenu_C:OnOpen` 1 ms later. The prompt was back on
    the next frame, with the game log's `Decide` key style. The final state equalled the first,
    the chest was still untouched (`nearest`), and the T saves kept their hashes until the exit.

Not shown for the chest: the trigger state of an opened chest, input while Hidden, and the state
after a level reload. Evidence: `local/remote-checks/chest/run/` (`frida.log`, burst frames 64–94,
host log, manifests, restore log). Restoration as for the Coin: 190 of 190, diff 0 from both
channels, Steam Cloud off, the lock released.

**In the mod** (`cv/collected_triggers.h`): the same two calls hide a collected placement's
trigger and show it again, gated as the probes were (unused, `Active`, `OverlapAllDynamic`, read
back). One Steam run with room95 at `6a2192f`
([Collected triggers in a room](ap-test-rig.md#collected-triggers-in-a-room-95)) hid the three
collected placements live, kept them hidden through a reconnect, showed them on unload and hid
them again after the reload. Not shown in the game: the hide at a cold field load, input while
hidden, and whether a prompt shows in the 1 s between the shows at unload and the hides after the
reload.

**Capacity for the Underground catalog (#124).** The module takes 27 placements, all of the
[catalog's](checks-rcu.md#underground-catalog-124) ground items. It also keeps 27 hidden
records. The AP layer still lists only the three published placements, so the catalog stays
inactive. The host refuses a state name that is asked again with another size
(game-mod-libs' `HostState`). Growing the four-slot block under its name would therefore lose
an earlier DLL's records across a reload, and their triggers would stay hidden. Instead, the
first four records keep the name and layout of the four-slot build
(`cvap.collected-triggers.hidden.v1`) and fill first. The other 23 are in
`cvap.collected-triggers.hidden.more.v1`. An upgrade reads the old records directly. After a
downgrade, the older DLL still shows the four it knows, and it does not touch the rest. A
trigger behind one of those is left hidden until its level reloads, or until a newer DLL checks
it against the game and shows it. Release at unload shows every record, so this only matters
after a failed release. A show that does not read back keeps its record, so a later load can
still try again. A trigger that is still in its slot but busy, loading or being destroyed, is
not read. It keeps its record and the job is retried. The level walk skips it too, so it
cannot be hidden or recorded twice. A record is dropped only when its slot holds another
object or none. A failed show no longer stops the job. The job still hides newly collected
placements and returns the first failure. The AP layer then tries once more after the usual
wait, and resumes its retries if that attempt succeeds. A failure that persists stops after
that second attempt until the set changes or a new field begins, and the same failure is logged
only once. A change first seen by a queued attempt counts as a change. An attempt deferred to a
quiet field keeps the failure state. Portable tests use a host state that refuses a size
change as the host does. They cover hiding and showing 27 items, an old record shown or kept
hidden after the upgrade, the first four records in the old layout, and a failed show recovered
by the next load. They also cover a busy trigger, listed and unlisted, a replaced or freed slot,
and a failed show beside a busy trigger and a new placement. The AP tests cover the second
attempt and its single log, a set first seen by a queued retry, and a deferral between two
failures. Not run in the game: 27 hides in one job, that job's cost against the performance
budget, a busy trigger and a refused show.

## Chest contents

[Chests](chests.md) are a separate location kind. A chest can run the field-item interaction
itself on a spawned `BP_FieldTriggerItemWithin_C` in the opening tick. The pickup observer
excludes that class from both the gain and hold-only paths so it cannot count the contents
as another location.

## Open

*   Check vestiges, weapons, interrupted animations and the non-placement uses of field-item
    triggers during #9's playthrough. The four samples used the common ground-item path.
*   Trace the serialized hold-state identity. #9 owns the location table key decision.
*   #111's live gaps ([Gaps](#gaps-after-the-steam-run)): the disabled Coin's notice, UC4, the
    rig's Add4, a revisit, the `Found` reward's feedback, a cancelled pickup, a busy session, and
    D's empty box ([Notice runs](#notice-runs)). The benchmarks are within the 1 µs mean; the real
    input calls were over it in three runs (2 calls each).
