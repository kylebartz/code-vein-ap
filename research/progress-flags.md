# Writing progress flags

Steam 1.53.93354. The development commands for this study are in the
[README](../README.md#running-a-development-build). Use Offline and restore the original
save files after the experiment.

## Entry points

*   `/Script/Extensions.AppSaveManager:SetGameProgress(Symbol, WorldContextObject, Flag)`
    writes boolean and ordered story symbols. Use `CheckGameProgress` on the same save context
    to verify the result. Story milestones such as `Vol_St02_A` are absent from `BoolMap`.
    An unset story symbol and an unknown symbol both read as false. The table and the flag
    journal are described in [engine.md](engine.md#the-progress-flags-setters-and-loads).
*   `/Script/Extensions.ScenarioProgressLoader:ReloadProgress` is a BlueprintNativeEvent.
    Its native implementation is an empty return (decompiled in
    [engine.md](engine.md#hooking-a-member-function)). The command dispatches the loaded
    actor's override through ProcessEvent.
*   `/Script/Extensions.CheckPointUIComponent:RequestPlayerSpawnToCheckPoint` takes a field
    and point from the checkpoint definitions. The co-op mod found the spawn path
    ([prior-art.md](prior-art.md)).
*   `/Script/AssetRegistry.AssetRegistryHelpers:GetAsset` accepts an `AssetData` whose
    `ObjectPath` names the article. The Dumper-7 SDK documents its layout. On this build,
    the native function at RVA `0x5E18690` uses only that field for both loaded lookup and
    loading by path (decompile from the reflection thunk).
    The census identifier `CodeVein/Content/Path/Article` becomes the object path
    `/Game/Path/Article.Article`. See [locations.md](locations.md#keys).

## World changes

Compare the same Offline test save before writing the symbol, after writing it, after
`reload-progress`, and after reloading the level. Check the world and the corresponding
game state separately. The flag journal records a table change even when the world behaves
the same. The reward traces show the complementary case: a genuine Depths reward can precede
its defeat flag by several ticks ([bosses.md](bosses.md#live-battles)).

The census provides independent identities for the test objects. The Antique Coin on
`St02_Underpass_GameBP.FieldTrigger_Item_C11_12` uses `IAF_Expendables_NonEssential_9`;
Oliver Collins's arena uses `Boss_St02`; the Den of the Dead uses `Boss_PDFixed09_Main`
for its main boss. The latter symbol is among the game's Mistle-rest writes recorded in
[engine.md](engine.md#hooking-a-native-function). In `DT_ProgressSymbol`, the St02 and St05
rows are `MainProgress` at levels 20 and 30 respectively, while the `Get_BC` row is
`FreeBool` and includes `Get_YakumoBC`.

### Development command checks

`give` added two Awake MJ018 and two Queen Tungsten. A separate object-array pass found the
debug small HP recovery article absent before requesting its full package path
(`CodeVein/Content/CppMigrationWork/Item/Debug/DA_DebugItem_01`). The asset helper loaded it by
path and the inventory query then saw one. The game's acquisition queries also confirmed
Atlas and Cleansing Light after giving their article paths. Atlas opened a confirmation dialog.
A checkpoint spawn into Home Base waited on the loading screen until the dialog was dismissed with
Enter, then spawned normally.

The standard checkpoint definition asset
`/Game/Environment/MetaData/CheckPointPosition.CheckPointPosition` reported field IDs 0 for
Home Base, 1 for Ruined City Underground and 2 for Ruined City Center. Point 0 spawned at
Home Base's Mistle and at each area's Entrance checkpoint. Field ID 1000 was rejected against
the live definition count.
The player object changed across each completed spawn. The boot tool chose Offline and
Continued to the Underground Entrance. Let its Frida attachment end before reloading the mod,
since the attachment temporarily patches the ProcessEvent signature. `kill` produced one
observed death and a new player pawn on respawn. The final hot reload passed all 11 in-game
suites with a 33.7 ms first tick.

### Underground Entrance and Home Base

Tested on a disposable Offline copy of an Underground Entrance save before Oliver's fight.
Comparisons used `CheckGameProgress`, the placed actors' reflected state, and inventory count
or acquisition queries. A trip to Home Base and back streamed the Underground level out and
in and replaced the controlled pawn.

| Write | Before scenario reload | After scenario reload | After level reload |
|---|---|---|---|
| `IAF_Expendables_NonEssential_9 = 1` | The symbol read true. The Antique Coin actor was present, visible by its actor flag, collidable, and `bGetItem = false`. Inventory stayed at zero. | The Underground had zero loader overrides. The Home Base loader ran successfully on the intervening trip. | The same Coin actor was present with the same visibility, collision and `bGetItem = false`. The article flag alone does not mark its placement taken. |
| In order, `Vol_St02_A = 1` after `e01300` | The next symbol became true. `Vol_St02_B`, `e01500` and `Boss_St02` stayed false. | There was no Underground loader to run and the player stayed at the Entrance. | The symbol was still true on returning to the Entrance, with `Boss_St02` still false. This test did not run the rest of the St02 script. |
| Out of order, `Reached_St05 = 1` with Oliver undefeated | `Vol_St02_B`, `e01500`, `e01700` and `Boss_St02` all started reading true immediately. Home Base's loaded NPC positions had yet to change. | Home Base ran one Blueprint override. Yakumo moved from about `(-41650, 665)` to `(-41770, -1126)` and a different Louis actor was present. | The City Entrance loaded and had its own scenario loader. Returning to the Underground still spawned Oliver as an ally and left his arena absent from the sampled objects even though the defeat symbol read true. The write and the loader ran without playing the fight or its scripted transition. |
| `Boss_St02 = 1` in a separate Continued run before Oliver's fight | Oliver's defeat symbol and preceding St02 milestones read true. The loaded arena still had both `bIsActiveBossArea` and `bIsBossDefeated` false. The Juggernaut Sledgehammer count, its acquisition symbol and the Berserker acquisition symbol stayed zero. | There was no Underground loader override. The arena actor still reported defeat false while the story symbol read true. | After reentering, the defeat symbol still read true and the arena actor was absent from the sampled objects. The weapon and Blood Code reward state still read zero. |
| `Boss_PDFixed09_Main = 1` | The Den of the Dead main-boss symbol became true in the table. The run was in the Underground, away from the Depths fight. | There was no Underground loader override. The next Mistle rest wrote it back to false in the same batch as 59 unchanged boss writes. | It was still false after leaving and returning. This is a resettable Depths boss symbol. The test did not enter the Den itself. |
| `Get_YakumoBC = 1` | The symbol read true. `CharacterHelper:IsAcquiredBloodCode` still returned false for Atlas. | Atlas remained absent after the Home Base override ran. | Atlas was still absent on returning to the Underground and on reaching the City Entrance. |

Clearing `Vol_St02_A` after the direct `Boss_St02` experiment rewound the sampled story
state to `e01300`. The later St02 milestones, including `Boss_St02`, returned to false.
Reapplying `Vol_St02_A` then advanced only to that symbol.

Returning to Home Base after visiting the City reproduced the moved Yakumo and replacement
Louis. No halt or crash occurred in that round trip. In the Underground, Oliver was still an
ally even when the table reported his defeat. This is a concrete divergence between the
scripted sequence and the symbols it normally writes.

A full quit and Continue recovered the updated Antique Coin and Yakumo flags and both article
grants from the save. `Boss_PDFixed09_Main` was also true again, matching the earlier saved
value. The later, unsaved story edits were absent. A streamed level reload retains the live
table. A full Continue gets the state captured by the last autosave.

Home Base and Ruined City Center each had one active loader. The Underground Entrance had none.
A zero-count response means that no Blueprint override ran. The explicit scan and reload cost
about 31 ms in the Underground and 35 ms in Home Base, measured as the queue's longest tick
after each command. The development command runs this only on request.

### Open

*   R1 must test each area's actual entry, boss, exit and cutscenes. A later symbol can make
    earlier checks read true while gameplay objects still reflect a different sequence.
*   The serialized placement hold state is tracked separately by #7 and #9.
