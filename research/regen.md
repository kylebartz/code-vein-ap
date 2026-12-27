# Regeneration upgrades

Steam 1.53.93354, verified in an Offline disposable save in Ruined City Underground.
A factor is a consumable article while the player is holding it. Using it removes the article
and increases one of two independent Regeneration levels on the player. The
[census](locations.md) identifies the articles by asset path.

| Inventory article under `CodeVein/Content/Items/Category/BuildUpPlayer/` | On use | Live result at level 0 → 1 |
|---|---|---|
| `DA_Item_BuildUp_EnhancePlayer_1` (Regen Extension Factor) | Raises usage-count level | 3 → 4 Regeneration charges |
| `DA_Item_BuildUp_EnhancePlayer_2` (Regen Activation Factor) | Raises heal-value level | 350 → 470 HP per charge |

## Inventory and upgrade levels

We granted one of each article with the development `give` command at the Underground Entrance
Mistle. The inventory showed one of each and both levels remained zero. The progress journal
recorded `ItemGained` and a boolean write to `IAF_BuildUp_EnhancePlayer_1` or
`IAF_BuildUp_EnhancePlayer_2` on the corresponding grant. The symbols track article acquisition.
From the inventory, selecting **Use** for Activation first and then Extension triggered
`Func_Item_BuildUp_EnhancePlayer_2_C:OnStarted` and
`Func_Item_BuildUp_EnhancePlayer_1_C:OnStarted`, respectively. Each use raised only its own level.

The four getters are reflected on `/Script/Extensions.CharacterHelper` and take the player
actor as their target. The level getters return integers. The heal-value getter returns a float.

| Sample | `GetRegenerationHealValueLevel` | `GetRegenerationUsageCountLevel` | `GetRegenerationHealValue` | `GetRegenerationUsageCount` |
|---|---:|---:|---:|---:|
| Before and after both grants | 0 | 0 | 350 | 3 |
| After using Activation | 1 | 0 | 470 | 3 |
| After using Extension | 1 | 1 | 470 | 4 |
| After a checkpoint teleport and pawn replacement | 1 | 1 | 470 | 4 |
| After restarting the game and continuing Offline | 1 | 1 | 470 | 4 |

Both used factors were absent from the inventory after the restart. The two levels survived
deaths and a new process loading the saved game. On a new pawn, the effective values can
briefly read zero while the game initializes it.

The Steam SDK dump locates the live values at the reflected fields
`/Script/Extensions.HumanContextComponent.RegenerationHealValueInfo` and
`RegenerationUsageCountInfo`. Each struct has a `Level` and its effective value
(`HealValue` or `HealUsageCount`). The award path can use the corresponding
`CharacterHelper:SetRegenerationHealValueLevel` and `SetRegenerationUsageCountLevel` as
candidates for applying the number of received factors directly.

## Direct upgrade

`CharacterHelper:SetRegenerationHealValueLevel(target, InLevel)` and
`SetRegenerationUsageCountLevel` update both the level and effective value in the setter
call. At level 2 the native getters returned 530 HP and 5 charges, starting from 350 HP
and 3 charges. The Activation setter clamped a request for level 10 to level 6 (1,050 HP).
Extension level 7 gave 10 charges. The command supports up to those levels. Counting the
quantity in every [placement census](locations.md) row for the two factor articles gave
six Activation Factors and seven Extension Factors. Both totals fit those levels.

The article census shows `ArticleContext.bIgnoreSaving` enabled for both consumable factors.
The development `give` command still exercises the vanilla inventory form. `ensure-regen`
applies the received factor count as a minimum level, keeps any higher current level, and
uses the game's pickup indicator for the levels actually added. Reapplying level 2 or asking
for level 1 after the level 2 grant produced no setter call and no notice. Resting at a
Mistle saved both levels. After quitting and continuing Offline, both level 2 ensures
reported the level already present.

## Unused factors after cold Continue

In #17 we granted both articles on a disposable Offline save at Underground Entrance and rested at
the Mistle. The character file changed on disk. After ending the process, a new process loaded
the save through Offline Continue. The development inventory command and the native
`CharacterHelper` level getters returned the following.

| Sample | Activation carried / stored | Extension carried / stored | Heal level | Usage level |
|---|---:|---:|---:|---:|
| Before grants | 0 / 0 | 0 / 0 | 0 | 0 |
| After grants, before rest | 1 / 0 | 1 / 0 | 0 | 0 |
| After cold Continue | 1 / 0 | 1 / 0 | 0 | 0 |

After the cold load, `/Script/Extensions.CharacterHelper:UseItem` accepted and consumed each
article. The next sample after Activation use read heal level 1. The Extension request
returned success with usage level 0 in the same call, and the item was gone in the subsequent
inventory read. A separate Extension-only cold Continue repeated the use and sampled subsequent
ticks. Usage level rose from 0 to 1.

Each unused article survived in carried inventory despite the census value of
`ArticleContext.bIgnoreSaving`. The experiment does not explain how the game saves or recreates
the articles. Storage persistence for factors already in storage was outside this test.

## Delivery

Issue #76 follows the room's option, which arrives with the slot data: with it off or absent a
factor is delivered as the article, as vanilla does; with it on, `ensure-regen`'s minimum level
rises to one more than the factors received and picked up, and a factor past level 6 or 7 is held as
unsupported. Until the option is known a factor is held and comes back on the next connection: the
library doesn't cache slot data, so a session started Offline never learns it, and neither does a
character loaded Offline after another one's connection closed. In a local probe the
rig's room, which has no option, received the Activation Factor as a carried article; the probe's
offline cold start held it with the Regen reason. The rig's
[extended rooms](ap-test-rig.md#extended-rooms) (#18) send the option. With it off, two Activation
and one Extension receipt arrived as carried articles and the levels stayed 0. With it on, no
article was created; heal level went 0 → 1 → 2 (350 → 470 → 530 HP) and usage level 0 → 1 (3 → 4
charges), unchanged after a native save and a reconnect. In both rooms the articles or levels and
the binding (applied 3) were the same after a native save, a process restart and a Continue, and
again after the reconnect replayed the receipts ([cold Continue](ap-test-rig.md#extended-rooms)).
The cap was not reached live.

## Open

*   The Regen cap hold (past level 6 or 7) has only the fake-server tests.
*   Measure the effects of Regeneration passives on the effective values.
