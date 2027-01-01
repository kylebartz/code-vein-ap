# Ruined City Underground check keys

Steam 1.53.93354, Offline, 2026-12-25. Issue #9 exercised the integrated journal
from `88a8aa1` with isolated disposable saves. The comparison uses the placement and article
census from [#72](locations.md) and the Archipelago Manual's Ruined City Underground region.
The tables use vanilla counts. Placement keys are the level package basename followed by the
actor name, with the level stated above each table.

## Evidence and identity

*   **Ground items** use `LocationTaken`. The observer correlates the normal field-trigger
    interaction with the vanilla article and count, then records the persistent
    `HoldStateComponent:SetBooldata("State", true, true)` write. The actor's
    `FieldTriggerItemBase:bGetItem` became true and the pickup hid. A later pickup of the same
    article can write the same article flag without changing it. The two pickups still have
    different keys and separate hold writes. The item's acquisition flag can also be true in a
    save where its placement is still available. See [pickups.md](pickups.md).
*   **Chests** use `ChestOpened` after `ChestBase:Server_SetChestState` completes Opening →
    Opened. The chest owns the persistent `State=true`. The transient spawned item supplies the
    contents and does not make another placed location. See [chests.md](chests.md).
*   **Oliver** uses the arena's `BossDefeatSymbol`, `Boss_St02`, and one final-phase
    `BossRewards`. The game wrote `WAF_Hammer_A_Col2` on the reward tick and then wrote
    `Boss_St02` separately. `Boss_St02` belongs to the ordered main-progress row. The boolean
    flag journal does not emit a `FlagSet` for this ordered write. See [bosses.md](bosses.md)
    and [progress-flags.md](progress-flags.md).
*   **Mistles** use the placed `CheckPointBase` actor path. The independent observations used
    `CheckPointBase:IsOpened`, `HoldStateComponent:GetBooldata` with the actor's
    `HoldStateFlagName`, and a read of the progress table's `BoolMap`. The two observed
    player activations each wrote persistent `State=true` and changed the authored
    `ARRIVED_FLAG`. Checkpoint arrival and the post-boss script also set arrival flags.
    An input consumed by the controller is insufficient evidence of an activation.

The hold field is `State` in the placed actor's component. The test reads it with the native
getter on that component. This distinguishes the two open chest actors in the baseline from
their four unopened neighbours. A trace on the post-story
reload and return into RCU identified the hold record's game-side lookup name. The lookup
takes an `FName` containing the Blueprint class name, a space and the full object path.
The native hold setup reached the lookup at Steam RVA `0x6D0883E`, through the
`HoldStateComponent` initialization helper reached by its getter and setter. Examples are:

```text
BP_FieldTriggerItem_C /Game/Environment/St02_Underpass/Maps/St02_Underpass_GameBP.St02_Underpass_GameBP:PersistentLevel.FieldTrigger_Item_C11_12
BP_ItemBox_C /Game/Environment/St02_Underpass/Maps/St02_Underpass_GameBP.St02_Underpass_GameBP:PersistentLevel.BP_ItemBox2_1139
BP_CheckPoint_C /Game/Environment/St02_Underpass/Maps/St02_Underpass_GameBP.St02_Underpass_GameBP:PersistentLevel.BP_CheckPoint_Boss
```

The passage map's lookup likewise used the `Link_St02_St05` folder and its own map and
actor. The hold setup and bool setter refer to the storage fields `HoldStateFlags`,
`Flag` and `IsPersistent`. `State` is the field selected within that per-actor record.
This is the identity at game-side lookup, before any on-disk encoding. The table can use
the shorter level and actor key because it was unique in the census and all observed
RCU keys matched it.

## Placement reconciliation

### Ground items and chests

Level `St02_Underpass_GameBP`, except the passage map on `St02_St05_GameBP`.

| Actor | Kind | Vanilla | Article | Manual description | Journal tick |
|---|---|---|---|---|---|
| `FieldTrigger_Item_UC5` | ground | Map: Den of the Dead ×1 | `DA_DungeonKey_1` | Tunnel to City Center | Fresh 9066 |
| `BP_FieldTriggerItem_Add1` | ground | Awake MJ018 ×1 | `DA_Item_BuildUp_EnhanceBc_1` | Awake MJ018 group | Fresh 5207 |
| `BP_FieldTriggerItem_Add2` | ground | Awake MJ018 ×1 | `DA_Item_BuildUp_EnhanceBc_1` | Awake MJ018 group | Fresh 5337 |
| `BP_FieldTriggerItem_Add3` | ground | Awake MJ018 ×1 | `DA_Item_BuildUp_EnhanceBc_1` | Awake MJ018 group | Fresh 5468 |
| `BP_FieldTriggerItem_Add4` | ground | Awake MJ018 ×1 | `DA_Item_BuildUp_EnhanceBc_1` | Awake MJ018 group | Fresh 5599 |
| `FieldTrigger_Item_C` | ground | Regen Inducer ×5 | `DA_Item_Expendables_Recovery_1` | Ledge in chasm room | Fresh 5730 |
| `FieldTrigger_Item_C10` | ground | Ichor Concentrate ×1 | `DA_Item_Expendables_Recovery_2` | Ichor Concentrate group | Fresh 5860 |
| `FieldTrigger_Item_C11_12` | ground | Antique Coin ×1 | `DA_Item_Expendables_NonEssential_9` | Between lockers | Fresh 5990 |
| `FieldTrigger_Item_C12` | ground | Loss Shard (S) ×1 | `DA_Item_Expendables_ReplaceExp_1` | Starting Mistle shard pair | Fresh 2225 |
| `FieldTrigger_Item_C13` | ground | Queen Iron ×1 | `DA_Item_BuildUp_EnhanceWeapon_1` | Queen Iron group | Fresh 6121 |
| `FieldTrigger_Item_C14` | ground | Local Pennant ×1 | `DA_Item_Expendables_NonEssential_8` | By second Mistle | Fresh 13138 |
| `FieldTrigger_Item_C15` | ground | Dagger ×5 | `DA_Item_Expendables_Support_14` | Dead Lost by chasm | Fresh 6382 |
| `FieldTrigger_Item_C16` | ground | Yellowed Book ×1 | `DA_Item_Expendables_NonEssential_2` | First item on shelves | Fresh 6511 |
| `FieldTrigger_Item_C2` | ground | Loss Shard (S) ×1 | `DA_Item_Expendables_ReplaceExp_1` | Starting Mistle shard pair | Fresh 2076 |
| `FieldTrigger_Item_C3` | ground | Queen Iron ×1 | `DA_Item_BuildUp_EnhanceWeapon_1` | Queen Iron group | Fresh 6642 |
| `FieldTrigger_Item_C4` | ground | Geisha Noodles ×1 | `DA_Item_Expendables_NonEssential_38` | Second item on shelves | Fresh 6772 |
| `FieldTrigger_Item_C5` | ground | Chemical Light ×10 | `DA_Item_GameSystem_Milestone_1` | By Oliver | Fresh 6903 |
| `FieldTrigger_Item_C6` | ground | Well-worn Tool ×1 | `DA_Item_Expendables_NonEssential_21` | Room past Louis | Fresh 7032 |
| `FieldTrigger_Item_C7` | ground | Venom Cartridge ×3 | `DA_Item_Expendables_Support_15` | Before ascending staircase | Fresh 7163 |
| `FieldTrigger_Item_C8` | ground | Loss Shard (S) ×1 | `DA_Item_Expendables_ReplaceExp_1` | Second item after ascending staircase | Fresh 7293 |
| `FieldTrigger_Item_C9` | ground | Queen Iron ×1 | `DA_Item_BuildUp_EnhanceWeapon_1` | Queen Iron group | Fresh 7424 |
| `FieldTrigger_Item_R3` | ground | Regen Extension Factor ×1 | `DA_Item_BuildUp_EnhancePlayer_1` | In Mistle root | Fresh 7555 |
| `FieldTrigger_Item_UC2` | ground | Vivifier ×1 | `DA_Item_GameSystem_ReturnCp_2` | Dead Lost on lower ridge | Fresh 7686 |
| `FieldTrigger_Item_UC3` | ground | Loss Shard (L) ×1 | `DA_Item_Expendables_ReplaceExp_3` | Dropdown ledge past Louis | Fresh 7817 |
| `FieldTrigger_Item_UC4` | ground | Awake MJ018 ×1 | `DA_Item_BuildUp_EnhanceBc_1` | Surplus Awake in census join | Fresh 7948 |
| `FieldTrigger_Item_UC6` | ground | Ichor Concentrate ×1 | `DA_Item_Expendables_Recovery_2` | Ichor Concentrate group | Fresh 2373 |
| `FieldTrigger_Item_UC7` | ground | Vivifier ×1 | `DA_Item_GameSystem_ReturnCp_2` | Near tunnel to City Center | Fresh 8935 |
| `BP_ItemBox2_1139` | chest | Heavy Axe ×1 | `DA_WeaponArticle_Hammer_B` | First chest | Fresh 2599 |
| `BP_ItemBox3_1607` | chest | Queenslayer Thorn ×1 | `DA_JinkakuArticle_Longcoat8` | Guarded chest | Fresh 8155 |
| `BP_ItemBox4_2171` | chest | Blue Hounds ×1 | `DA_JinkakuArticle_Drape2` | Chest through shortcut door | Fresh 12716 |
| `BP_ItemBox6_3891` | chest | Lost Bayonet ×1 | `DA_WeaponArticle_Bayonet_I` | Second chest | Fresh 11713 |
| `BP_ItemBox7_4718` | chest | Queenslayer Blade ×1 | `DA_WeaponArticle_Sword_A` | Chest after Bloodspring room | Fresh 8584 |
| `BP_ItemBox_638` | chest | Queenslayer Greatsword ×1 | `DA_WeaponArticle_LargeSword_A` | Chest on dropdown ledge | Fresh 12966 |

Manual descriptions are shortened from its location names. The Manual gives separate locations
and item names. The counts in the table come from the census and match the journal's item counts.
The join has one candidate for each journal actor path. Equal articles still leave some Manual
descriptions ambiguous. The two early shard descriptions match the pair `C2` and `C12`.
The two Ichor Concentrates and three Queen Irons likewise match their groups. The Manual lists
four Awake MJ018 locations, while five actors give one each. The census join calls `UC4` the extra
row. This establishes the extra copy, with no one-to-one Manual mapping for all five identical
articles. The passage map is included by the Manual under RCU and by the guide under City Center.

### Save and replay

The initial disposable Entrance slot had three missing pickup actors (`C2`, `C12`, and `UC6`)
and two chests with `ChestState=Opened` (`BP_ItemBox2_1139` and `BP_ItemBox6_3891`). A full
Continue on that copy restored the original placement state after the first interrupted attempt.
The fresh prologue copy started with those three actors present and both chests closed. All 33
item events in the table came from that fresh copy. The run used checkpoint travel and actor
positioning, normal player interaction, and health assistance. It tested the reward paths without
establishing the vanilla route or its gates.

Resting at `BP_CheckPoint2` after the item route changed the slot's file hash. A new game process
and Offline Continue kept that hash. All 27 taken pickup actors were absent, the six chests
reported `ChestState=Opened` and `State=true`, and the three previously visited Mistles remained
open with hold and arrival state set. The loaded arena was still undefeated at this point.
The reload emitted no pickup, chest or boss events. Repeated inputs at the opened Lost Bayonet
chest in the fresh run had also emitted no further `ChestOpened`.

The journal join found 27 distinct ground keys and six distinct chest keys in that save, with
zero unmatched keys, ambiguous census matches or repeat events. The episode on the earlier
Entrance slot recorded 22 pickups and four chests separately. The repeat awards on the fresh copy
were from different initial save states.

### Mistles

Each row's level is `St02_Underpass_GameBP`. All four authored arrival flags are the full
placement keys. There is no vanilla item count. The Manual has one Bloodspring entry and
does not index all four travel points.

| Actor | Fresh pre-state | Independent evidence |
|---|---|---|
| `BP_CheckPoint_Start` | Initially active by class instance setting | First RCU checkpoint arrival changed `ARRIVED_FLAG` at tick 1570. Arrived open with hold true. |
| `BP_CheckPoint1` | Closed, hold false, arrival false | Player E activated it and the flag changed at tick 13458. |
| `BP_CheckPoint2` | Closed, hold false, arrival false | Player E activated it and the flag changed at tick 13837. A second E rested. |
| `BP_CheckPoint_Boss` | Closed, hold false, arrival false | The post-memory sequence set the arrival flag at tick 31043, without a Mistle input. On reload and return to the arena, the Mistle was already open with hold and arrival true. |

The opening of a previously closed Mistle can write the same persistent `State=true` twice.
The arrival journal only emitted one flag change per Mistle. The first checkpoint's arrival
is special. An authorized travel request from the fresh prologue copy made the game set the
arrival flag, but the checkpoint was already open and its authored `bActivatedInInitialState`
was true. On the populated baseline, Continue also showed the flag already set. Treat that
checkpoint as an initial arrival rather than an observed closed-to-open player activation.

### Oliver Collins

The Manual's **Beat Oliver Collins** matches
`St02_Underpass_Enemy.BP_BossArea_St02`, key `Boss_St02`. The fresh run entered the arena by
positioning, then used ordinary attack input after reducing the enemy's HP. The game played the
intro and defeat sequences, and the observer emitted one final Phase 1 event at tick 4157.
The host reward was one Juggernaut Sledgehammer (`DA_WeaponArticle_Hammer_A_Col2`) as in the
census. Guest rewards were empty. The two co-op lists each configured one
`DA_Item_Other_EnhanceOath_2`. Those configured rows are separate from the observed Offline
reward. The earlier replay also emitted one event on its own disposable copy at tick 5723. A cold
Continue after the story autosave retained the weapon's acquisition flag. Returning to
the boss checkpoint showed the arena actor absent and produced no new reward event.

### Bloodspring

The Manual's **Activate Bloodspring** is a separate scripted interaction. The guide places
it before the next Mistle and the Queenslayer Blade chest.
[Ruined City Underground walkthrough](https://video-game-guide-walkthrough.supersoluce.com/solution/code-vein-guide-walkthrough/ruined-city-underground/)

On the earlier pre-boss copy, the actor was
`St02_Underpass_GameBP.BP_ScenarioPlayTrigger_e01600_Starter_25`, a
`ScenarioPlayFieldTrigger` whose flow is `BP_ScenarioFlowDiagram_e01600_C`. Positioning
next to it and pressing E played the Bloodspring scene. The native hold trace recorded
`State=true` with persistence enabled. The actor was gone when play resumed and the
Bloodspring was visibly restored. There was no integrated pickup event or article gain
during the interaction. The key is the scripted actor path, with its hold write evidence.
The ordered symbol `e01600` identifies the associated story sequence.

### Berserker Vestige Core

The Manual's **Berserker Vestige Core** has no placed pickup in the census. After the fight,
normal movement and E by the red vestige started the story sequence. The independent trace
saw `e01806` and `e01900` via `ScenarioManager:SetProgressFlag`. The memory used normal
movement and, where the route stalled, positioning through its trigger volumes. The game
displayed the Berserker acquisition dialog. The reward sequence also issued the native
item gain for one `DA_Item_BloodCrystal_CrystalCore_154`, the census article for the Core.
It belongs to a scripted source, with a distinct article from the unlocked Blood Code
`DA_BloodCode_Kyosenshi`.

```text
journal ItemGained tick=31058 article=DA_Item_BloodCrystal_CrystalCore_154 count=1 owner=BP_Player_C_8
journal FlagSet tick=31058 name=IAF_BloodCrystal_CrystalCore_154 map=BoolMap old=0 new=1 setter=SetGameProgress
```

The Core has no `LocationTaken` actor event. For the scripted check, use the Core's
article key `IAF_BloodCrystal_CrystalCore_154` in the context of the post-Oliver reward.
The flag shows first possession, and the matching native gain shows the reward.
The ordered story table also contains `GetBC_Kyosenshi`. The run observed the acquisition
dialog and the Core flag. A cold Continue after the story autosave retained the flag and
`CharacterHelper:IsAcquiredBloodCode` reported Berserker owned. A write of the ordered
symbol remains unverified.
The Manual files its three starting slots and the Louis Blood Code gift in the same region.
Those entries are the character's starting equipment and a Home Base interaction. They
are outside the RCU placement and post-boss script check set.

## Underground catalog (#124)

**Offline evidence, 2026-12-30.** The [catalog](../data/README.md#underground-catalog-124)
covers the 27 ground keys and six chests above, plus Oliver. All 34 matched the Steam
1.53.93354 census by level and actor or boss symbol. Article paths and counts matched
`ItemArticle`, the one `SpawnItemInfos` row or the one host `BossAreaRewards` row.
Queenslayer Thorn uses the package suffix `LongCoat8` and object suffix `Longcoat8`.
Mistles, Bloodspring and the scripted Core stay separate. The five preview locations keep
their IDs. The new descriptions of identical drops are provisional landmark labels.

UC7 lies [past the arena](bosses.md) and UC5 is on the City Center link map. The assisted
journal does not prove either reachable before Oliver. As a precaution the offline generator
requires the Seal at both when gated, so it cannot place that player's Seal there.
This models a placement restriction only. Verify the route and story prerequisites before
adopting these rules in the player world.

Using the [map calibration](poptracker.md#map-calibration) meshes and both existing shifts
with the 34 keys reproduced three overlapping pairs at 30 pixels. Add2 overlaps C8, C13
overlaps the second chest and C16 overlaps C4. UC5 projects below the map. Add1 and C10
each have two floors in projection. A single nearest point in the flat image cannot resolve
their approaches. The Checks Only pack has no new map markers.

**Activated, 2026-12-31 (portable only).** The mod, the apworld and the tracker now build this
catalog by default (data version 3) and refuse data version 2 rooms; see
[Activation](shared-data.md#activation-124-wave-38) for the tests and their red runs. Every
placement has the interception the preview's placements use: a ground rule matched by level
and actor that withholds the release's own gain of the placement's article and count, a chest
rule in its own slot with the award guard, and Oliver's reward guard. Every receipt is a census
article granted through the [development grant path](granting.md#awards), whose samples covered
a bundle, a veil, the map, the Regen Extension Factor and weapons. Only some placements and
kinds were exercised in the game, so the list under [Open](#open) stands before players use it.

## Open

*   **Before players use the 34-check catalog (#124, needs the game).** In the game, replacement
    was verified only at Add4 and the Coin (ground), the first chest (a weapon) and Oliver. A
    release whose gain isn't the one the withhold expects would give the vanilla item as well as
    the check, so replace and report a sample of each new case on Steam: a bundle (C, Regen
    Inducer ×5), the map at UC5 after the level change to `St02_St05_GameBP`, the Regen Extension
    Factor (R3), UC7 past the arena, and a veil chest (BP_ItemBox3_1607 or BP_ItemBox4_2171).
    Deliver a bundle, the map and a veil as receipts. Run `task game-test` with 27 published
    ground rules and six chest rules (the measured budgets had three and one), hide a collected
    ground item on each level, and save, reload and cold Continue with pending extra-block
    checks. Restore the disposable saves afterwards.
*   Walk the exit-side route and check which placements can hold progression, which decides
    UC5's and UC7's Seal restriction. Resolve the [remaining map overlaps](poptracker.md#map-calibration),
    the Mistle and off-floor positions, compare each label and marker in the game and test the
    full pack at use size; until then the 29 new checks have no map marker.
*   The save binding doesn't record the data version: a character bound to a data version 2
    room would treat a new room with the same seed name and slot as its own
    ([data/README.md](../data/README.md#data-version-3)). Use fresh rooms and characters.
*   Trace the file encoding and exercise a safe suppression and mark-taken path in the save
    and M4 work (#17, #20). The RCU trace stops at the game's hold-record lookup.
*   Outside RCU, verify the Gaol ending variants' durable signal, first-kill unique drops with
    and without their article already owned, and the Home Base entitlement triggers. The RCU
    run supplies no live result for those cases or a full two-phase fight. See
  [locations.md](locations.md) and [bosses.md](bosses.md).
*   This area has no placed vestige part. A live ordinary vestige pickup remains a separate
    sample from the scripted Core and the [Io restoration](restorations.md) cases.
