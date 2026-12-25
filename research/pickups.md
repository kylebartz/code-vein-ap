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

## Chest contents

[Chests](chests.md) are a separate location kind. A chest can run the field-item interaction
itself on a spawned `BP_FieldTriggerItemWithin_C` in the opening tick. The pickup observer
excludes that class from both the gain and hold-only paths so it cannot count the contents
as another location.

## Open

*   Check vestiges, weapons, interrupted animations and the non-placement uses of field-item
    triggers during #9's playthrough. The four samples used the common ground-item path.
*   Trace the serialized hold-state identity, and choose and verify the suppression and
    mark-taken paths in M4. #9 owns the location table key decision.
