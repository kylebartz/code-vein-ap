# Story order

Steam 1.53.93354. Static bytecode audit (#11), verified against cooked assets, the existing
CUE4Parse census and the build's reflected parameter layouts. Run
[`task story-audit`](../tools/README.md#the-story-audit) on the stock install to reproduce the
inventory in `local/story-audit/report.json`.

## Extraction coverage

Ten paks (five base and five stock patches) contributed 214,803 effective files, matching the
independent CUE4Parse census (#72). All 82,074 effective package headers were read, including all
797 maps. The 651 packages with names from the target list contained 4,410 exported UFunctions
and all decoded. No package or function reported an extraction gap. The independent raw byte
probe found no unconfirmed target call sites in the decoded scripts. Each of the 651 candidate
packages contained at least one call.

| Reflected callee in `/Script/Extensions` | Calls | Nonliteral `Symbol` operands |
|---|---:|---:|
| `AppSaveManager:CheckGameProgress` | 31 | 13 |
| `AppSaveManager:SetGameProgress` | 22 | 12 |
| `AppSaveManager:GetGameProgress` | 13 | 3 |
| `AppSaveManager:SetGameProgressInt` | 11 | 1 |
| `AppSaveManager:SetGameTempProgress` | 201 | 0 |
| `ScenarioActor:EvaluateExpression` | 1,119 | 3 |
| `ScenarioActor:GetProgressFlag` | 248 | 197 |
| `ScenarioActor:SetProgressFlag` | 324 | 48 |
| `ScenarioManager:SetProgressFlag` | 313 | 0 |
| **Total** | **2,282** | **277** |

All callees and parameter lists resolved. The 346 nonliteral arguments include the 277 symbols,
all 11 integer setter values and 58 context operands. Examples are `CallFunc_Array_Get_Item`
in the `Memory_e05600` map, the row member `NotifiedFlagSymbol` in
`BP_DLCKeyNotificationTrigger`, and `CallFunc_CountupFlagSymbols_ReturnValue` passed to the
integer setter in Coco's `UpdateCheckEx`. The tool leaves these expressions as written. The
Dumper-7 parameter declarations also distinguish `ScenarioActor:SetProgressFlag`'s `Guest`
from `ScenarioManager:SetProgressFlag`'s `Flag`. Treating `Guest = false` as a clear would
mislabel those calls.

## Evidence

These examples were checked by locating imported function indices and opcode/operand sequences
directly in the export bytes, separately from the expression walker. Offsets in the report count
from the start of the logical package.

| Package / function | Call and operands | Package byte |
|---|---|---:|
| `/Game/Cinematics/MemoryDen/Memory_e05600` / `ExecuteUbergraph_Memory_e05600` | `AppSaveManager:CheckGameProgress("Boss_St07_Suc", self)` | 1034617 |
| `/Game/Environment/St05_City/AssetLayout_St05` / `ExecuteUbergraph_AssetLayout_St05` | `AppSaveManager:SetGameProgress("Reached_St05", self, true)` | 28155 |
| `/Game/Cinematics/Scenario/St02_Underpass/Characters/e01500/Blueprints/BP_ScenarioFlowDiagram_e01500` / `ExecuteUbergraph_BP_ScenarioFlowDiagram_e01500` | `ScenarioManager:SetProgressFlag(self, "e01500", true)` | 7396 |
| `/Game/Cinematics/Scenario/Base02_Spa/Others/SpaMenu/Blueprints/BP_Scenario_Base02_SpaMenu` / `ExecuteUbergraph_BP_Scenario_Base02_SpaMenu` | `AppSaveManager:SetGameProgress("InSpa", self, false)` | 66392, 66677 |

The co-op pipeline also matched the per-package direct-call counts. Its import inventory alone
would say a function was referenced, without distinguishing repeated calls or their operands.
The [progress flag experiments](progress-flags.md) independently show how the world can diverge
from its story symbols after a write. For example, reaching the City can imply earlier milestones,
while an Underground reload can still spawn Oliver as an ally.

## Static area graph

Steam 1.53.93354. The graph has three kinds of nodes: placed level objects, scenario
functions and progress symbols. A **read** is an operand of a check, expression or authored
condition. A **write** is a setter site. A **scene edge** follows a branch, callback or
placed scene reference. The table lists the story-bearing edges. See the extraction
procedure below for the full call inventory, including unrelated acquisition and shop flags.

The area is the package's owning folder or the placed actor's map. An area-local read
can belong to an NPC interaction, boss intro or outro. Only the loader and placed
startup conditions are evidence about entry. A row in `DT_ProgressSymbol` gives the
ordered milestones for its lane. St05, St04 and St06 all have `ProgressLevel = 30`.
The row order alone supplies neither cross-lane prerequisites nor a route. A
`BossDefeatSymbol` in the census is the authored arena identifier. For the actual
relationship between that symbol and rewards, see [the live boss traces](bosses.md).

| Area and package family | Reads and conditions | Writes and transition evidence |
|---|---|---|
| Tutorial / Opening / Provisional Gaol (`St18`, `Opening`, `Base03`) | `Reached_Base03` belongs to the Opening lane. The audited Opening writers give no entry predicate for the initial spawn. | `BP_ScenarioFlowDiagram_e01203` and `e01206` write their scene symbols. Opening's `e01300` waits for deferred travel and scene completion, then writes `e01300` in the Underground lane. |
| Ruined City Underground (`St02_Underpass`) | `e01500`, `e01600` are scenario reads. No active loader override at the Entrance in the prior live test. | `e01500`, `e01600`, `e01700`, `e01803`, `e01806`, `e01900`, `e02000`, `GetBC_Kyosenshi`, `e02100` have setter sites. Arena `Boss_St02`. The post-boss memory and transfer to Home Base are separate edges below. |
| Home Base / Hot Spring (`Base01_Hideout`, `Base02_Spa`) | Home Base `SelectMap` reads `Last_Hideout`, `e02300`, `e09200` for layout selection. Its shared NPC exclusion path also reads `e04900`, `e03500`, `e04300`, `e06900`, `e08700` and `Boss_St12_Suc` for NPC exclusions. Spa reads `e06900`, `Last_Hideout`. | Home Base loader sets `CushionOff` for layout A02 and clears it for the other layouts. `e04500` has a three-scene prerequisite, below. `BP_ScenarioFlowDiagram_e07200` writes `e07200` in the St10 lane. Spa menu writes and clears `InSpa`. |
| Ruined City Center (`St05_City`) | `Boss_St05` in area scripts. `e07100` and `e10700a` also have local consumers. | `AssetLayout_St05` writes `Reached_St05` from the level script. `Vol_St05_A`, `e02450`, `e02500`, arena `Boss_St05`, `e02600`, `e02700`, `e02800`, `e05100`. The last two appear on different sides of the Home Base story interlude. |
| Dried-Up Trenches (`St04_Sandsea`) | No literal main-story check from the area-local audited calls. Home Base consumes `e03500`. | `e02900` / `e03000`, `e03100`, `e03200`, arena `Boss_St04`, then the `e03400sp_e03400_e03500` flow with deferred travel waits and writes of `e03400` and `e03500`. |
| Howling Pit (`St06_Geofront`) | Area scripts read `Vol_St06_A`, `Boss_St06`, `e04300`. Home Base consumes `e04300`. | `Vol_St06_A`, `e03700`, `e03800`, `e04000_before`, `e04000`, arena `Boss_St06`, `e04100` / `e04200`, `e04300`. The latter two flows have deferred scene continuations. |
| Cathedral of Sacred Blood (`St07_Duomo`) | Area scenes read `Reached_St07`, `Boss_St07`, `Boss_St07_Ret`, `Boss_St07_Ret_after`, `Boss_St07_Suc`, `e05900`, `e06100`. | Arena pair `SubBoss_St07`, `Boss_St07`. `Reached_St07_Boss`, `e05200`, `e05300`, `e05400`, `e05500`, `e05600`, `e05700`, `e05800`, `e05900`, `e06000`, `e06100` have setter sites. `e05500_e05600` links the successor outro to a memory callback. `e06000` is a later scene milestone, also read by the global goal cue. |
| Memories of the Player (`St17_Base_Out`) | No area-local literal main-story read identified in the audited calls. Its `Boss_St17` arena is separate from `Boss_St01`. | The `BP_ScenarioFlowDiagram_e00100_e00200` flow sets `e00100`, `e00200` and the language/platform variants `e00200_en`, `e00100_xbox`, `e00200_xbox`, `e00200_en_xbox`. Other scene setters include `e00300`, `e00500`–`e00800`, `e01000`. The Cathedral owns the `e00450` memory and `e00305` migration flows described below. The actual return spawn remains open. |
| Ridge of Frozen Souls (`St09_Mt_Snow`) | `Boss_St07_Ret`, `Boss_St07_Suc`, `Boss_St09`, `Boss_St09_Ret`, `e07200` are local reads. | `e06300`–`e07100` have writers, alongside arena `Boss_St09`, its restoration symbols and `Boss_St07_Ret_after`. `e06700_e06800` links to memory `e06800`. |
| Ashen Cavern (`St10_Cave`) | `Boss_St10`, `st10_DoorOpen` in area scripts. `e07200` and `e06125_Force` are St10 milestones with Home Base writers. | `Vol_St10_A`, `e07300`, arena `Boss_St10`, `e07500`, `e07600`, `e07750`. `BP_ScenarioFlowDiagram_st10_DoorOpen` plays and waits for the door scene only if its expression is false, then writes `st10_DoorOpen` after the scene. The ordered table spells it `St10_DoorOpen`. |
| City of Falling Flame (`St11_Firetown`) | `Boss_St11_Ret` and `Boss_St11_Suc` in local scenes. | `Vol_St11_A`, `e07800`, `e07900`, `e08000`, `e08100`–`e08700` and `e08000_GetKetsuei`. Arena `Boss_St11`. `e08200_e08300` links to memory `e08300`. `e08500_e08700` has multiple deferred scene continuations. |
| Crown of Sand (`St12_Sandcity`) | `e08800`, `Boss_St12`, `Boss_St12_Ret`, `Boss_St12_Suc`. | `Vol_St12_A`, `e08800`–`e09400` scene writers, arena `Boss_St12`. `e09000_e09100` links to memory `e09100`. `e09200` feeds Home Base's layout selection. |
| Crypt Spire (`St13_Fort`) | `e09500` sequence actor reads `Boss_St12_Suc`. `e10000` flow branches on `Boss_St12_Ret`. Preserve the trailing-space expression `"Boss_St12_Ret "` from the audit separately. | `e09500`, `e09600`, `e10000a`, `e10000b` have local scene setters. Arenas `Boss_St13_GK` and `Boss_St13_Mido`. `e10000` is the ordered table symbol. Equivalence to the suffixed scene symbols is unproven. |
| Provisional Government Outskirts (`St01_Base_Out`) | `BP_Scenario_e10055_0470` reads `Boss_St01` and all four successor `_Ret` symbols. | Arena `Boss_St01`, `e10040_io` and `e10055` scene writers. `e10055_0470` writes `Get_CruzBC` and waits for deferred travel. Its completion calls `TakeArticle` for one `DA_Item_BloodCrystal_CrystalCore` and requests `DA_BloodCode_Ishtar`. Actual receipt and the travel destination require separate evidence. |
| Provisional Government Center (`St14_Base`) | No area-local literal main-story read in the audited calls. The global goal cue reads `Reached_St14`. | `Reached_St14` in the ordered table, arena `Boss_St14` in the census. The audit supplies no local literal main-story setter. The cue reading `Reached_St15` is evidence of the next story state. |
| Gaol of the Stagnant Blood (`St15_Labo`) | `BP_BossAreaSelector_St15:SelectBossArea` branches on successor `_Suc` and `_Ret` symbols. Ending scenes also use Hades acquisition and `e10060_io`. | No authored `BossDefeatSymbol` on the three variants. `e10200` starts the fight. Ending flows write `ED01`–`ED04` and scene milestones. The final Home Base restore and the `e10800` / `e10800true` flows use distinct position tags. |
| Depths, DLC, Towers of Trials (`ProcDng`, `Cinematics/DLC`, `St21`–`St23`) | Treat Depths map and DLC unlock conditions separately from the main-story lanes. `BP_DLCKeyNotificationTrigger` reads through row member `NotifiedFlagSymbol`. | Native arenas have their own defeat symbols. DLC `e20100`, `e20200`, `e20300` have scene setters and deferred waits. Tower arenas use `Boss_Tower1_St21_*`, `Boss_Tower2_St22_*`, `Boss_Tower3_St23_*`. The sampled Depths reset does not prove Tower or DLC reset behavior. |

### Load evidence

The focused census found the following placed `ScenarioProgressLoader` subclasses
in main story stage maps. The cooked `SelectMap` overrides in the stage packages
listed here return immediately, with no direct progress read. The placed Ridge
instance `BP_ScenarioProgressLoader_St09_Mt_Snow2_2` uses the class
`BP_ScenarioProgressLoader_St09_Mt_Snow`, whose override also returns immediately.
The arrays below are authored choices. Their presence does not establish selection.

| Stage | Placed loader or authored choice |
|---|---|
| St02, St12, St17, Opening | No loader in the focused actor selection. The earlier RCU test also found zero active overrides at the St02 Entrance. Scene triggers and other native entry reads remain possible. |
| St04 | `St04_SubQuestLayout_01` |
| St05 | `St05_ScenarioLayout_010` |
| St06, St10 | Placed loader, no authored `layoutChoices_*` in the merged record |
| St07, St13, St01 | `St07_ScenarioLayout_Leda` in each stage's placed loader |
| St09 | `St09_ScenarioLayout_010` on `BP_ScenarioProgressLoader_St09_Mt_Snow2_2` |
| St11 | `St11_ScenarioLayout_010` |
| St14, St15 | `St05_ScenarioLayout_010` in each stage's placed loader |

### Branches and travel

These placed links come from the maps and merged Blueprint defaults. `ExclusiveSymbols`
and `InclusiveSymbols` are serialized trigger arrays. `KeyFlag`,
`DisappearCondition` and `ChangeVisualCondition` are authored reads. Their exact
application at native startup needs a live check.

| Placed actor (map) | Authored edge |
|---|---|
| `BP_ScenarioPlayTriggerBox_e01300` (`Base03_Slave_GameBP`) | Points to `e01300`, with `e01300` in `ExclusiveSymbols`. The flow package lives under Opening. |
| `BP_ScenarioPlayTrigger_e01600_Starter_25`, `BP_ScenarioPlayTrigger_e01806_Starter_100` (`St02_Underpass_GameBP`) | Point to `e01600` and `e01806`, respectively. Compare Bloodspring hold state and the post-boss memory in the RCU replay. |
| `BP_ScenarioPlayTriggerBox_e04500` (`Base01_Hideout_GameBP`) | Points to the Home Base interlude flow. `InclusiveSymbols` is `e03500`, `e04300`, `e02800`. `ExclusiveSymbols` is `e04500`, `e04600`, `e04700`, `e04900`, `e04950`. |
| `BP_ScenarioPlayTriggerBox_e05100` (`St05_City_GameBP`) | Points to its City flow with `e05100` in `ExclusiveSymbols`. |
| `BP_ScenarioPlayTriggerBox_e06000` (`St07_Duomo_GameBP`) | Points to the Cathedral flow with `InclusiveSymbols = [e05900]` and `ExclusiveSymbols = [e06000]`. |
| `BP_WarpPortal_114` (`St07_Duomo_GameBP`) and `BP_WarpPortal_68` (`St09_Mt_Snow_GameBP`) | Their `Destination` tags target the other map's `BP_WarpPortal`. This is a pair of authored travel edges. Neither tag specifies when the warp opens. |
| `BP_ScenarioPlayTriggerBox_Reached_St09` (`St09_Mt_Snow_GameBP`) | Points to `BP_ScenarioFlowDiagram_Reached_St09` with `Boss_St07_Ret_after` in `ExclusiveSymbols`. The flow writes that symbol. |
| `BP_WarpPortal_Event_St12_92` (`St12_Sandcity_GameBP`) and `BP_WarpPortal_53` (`St13_Fort_GameBP`) | The first targets `St13_Fort_GameBP.BP_WarpPortal`; the second targets `St12_Sandcity_GameBP.BP_WarpPortal_Event_St12`. The Crown portal declares check flags `e09300`, `e09400` and lock-progress symbol `Boss_St12`. The behavior of these three checks remains open. |
| `BP_ScenarioPlayTriggerBox_07200` (`Base01_Hideout_GameBP`) | Points to the Home Base scene with `InclusiveSymbols = [e07000]` and `ExclusiveSymbols = [e07200]`. The scene milestone is in the Ashen Cavern lane. |
| `BP_SuccessorsGate_St07_0`, `_2`, and `_1` (`St07_Duomo_GameBP`) | `KeyFlag` is `e06000` on the first two and `e05700` on the third. `BP_GateToMemory_634` uses `ChangeVisualCondition = Boss_St17`. This visual condition alone gives no memory entry rule. |
| `BP_SpDoor_st10a2_1589` (`St10_Cave_GameBP`) and `BP_Door_St09_St12_308` (`St12_St09_GameBP`) | `KeyFlag` is `e07200` on the Ashen Cavern door and `e08700` on the link door. The separate Ashen Cavern `st10_DoorOpen` transition has its own scene flow. |
| `BP_SuccessorsGate_St13_3` (`St13_Fort_GameBP`) | `KeyFlag = e05300`, a Cathedral milestone. Test the gate itself when arriving at Crypt Spire before that milestone. |
| Placed scenario NPCs (`St05`, `St07`, `St09`, `St11`, `St12`, `St14`) | `DisappearCondition` reads `!e02800\|\|Reached_St04` on City EscapedHumanFemale2; `!e05200\|\|e05700` on Leda; `e06900` on Cyllene; `e08400` on Thebe; `e09200` on Themisto2; and `Relics01_Hidden` / `Relics02_Hidden` on the Center relics. These are NPC layout inputs. |
| `BP_WarpPortalPoint_ReturnToBase_138` (`St13_St01_GameBP`) | Return portal has `VisibleFormula = !Boss_St13_Mido`. The Home Base outbound portal `BP_WarpPortalPoint_GoToSt13_74` checks clear count, the same absent defeat and DLC pack / acquisition predicates. These properties describe the DLC route. Ordinary passage gates remain open for investigation. |

*   **Opening → Underground → Home Base.** `BP_ScenarioFlowDiagram_e01300` resets the
    buddy at Start. On scene completion it writes `e01300`. Both the playback failure
    and success paths save the restore and respawn tag
    `St02_Underpass_GameBP.BP_ScenarioPositionTag_e01300.Scenario.PlayerStart` and call
    `SetBuddy(..., 6)`. The failure path bypasses the write.
    `BP_ScenarioFlowDiagram_e01806` enters with
    `CharacterHelper:SetBuddy(..., 0)`. A finished large-poly scene writes `e01806`.
    `PlayMemoryResidue("e01900")` can fail and skip the setter. Its successful completion
    callback writes `e01900`. The flow references `BP_ScenarioFlowDiagram_e02000_e02100`,
    which checks actual Berserker ownership, has its own grant sequence and calls
    `SaveRespawnPositionByTag` with the Home Base `BP_ScenarioPositionTag_e02100` player-start
    tag (and a trial variant). This is a respawn target. Actual player relocation needs the
    scene or a live trace. The [RCU run](checks-rcu.md) observed the memory, boss Mistle
    arrival, Core grant and Blood Code ownership separately.
*   **City, Trenches and Pit → Home Base → Cathedral route.**
    `BP_ScenarioFlowDiagram_e04500:ExecuteUbergraph_BP_ScenarioFlowDiagram_e04500`
    branches past `PlayLargePoly("e04500")` if any of `e03500`, `e04300`, `e02800`
    reads false. The successful chain writes `e04500`, `e04600`, `e04700`, `e04900`
    and `e04950` in that order. Each write has a separate scene completion callback.
    Failure exits can leave the earlier writes set. This proves a three-way convergence
    for the scene. The separate `e05100` City flow, the census map
    `Link_St05_St07/Maps/St07_St05_GameBP`, and the `Reached_St07` milestone locate
    the Cathedral path. The specific passage activation and physical access prerequisites
    are still open. The shared level 30 makes testing both branch orders important.
*   **Home Base layout.** `BP_ScenarioProgressLoader:LoadProgress` uses a forced map if
    supplied, otherwise calls `SelectMap`. A non-`None` selected map streams in before
    `DoUniqueCharacters`, `ExcludeCharacters` and `DoOverrideProgressFlags`.
    `BP_ScenarioProgressLoader_Base01_Hideout:SelectMap` chooses
    `layoutChoices_End` if `Last_Hideout`, otherwise B1 if `e09200`, A1 if
    `e02300`, or Start. The placed loader's arrays point to the ending map, five B
    variants, five A variants and the start map. All layout paths use the same exclusion
    tree, and the selected A02 layout sets `CushionOff`. In Spa, `SelectMap` reads
    `e06900` and `Last_Hideout` when choosing characters. The placed Spa loader has
    three candidate layouts: `None`, `Base02_ScenarioLayout_011_Test` and
    `Base02_ScenarioLayout_012_Test`. The [flag experiments](progress-flags.md#underground-entrance-and-home-base)
    saw rearranged Home Base NPCs and a City loader after advancing to `Reached_St05`, but
    Oliver and his arena diverged from the flags on an Underground reload.
*   **Cathedral → Memories of the Player.** `BP_ScenarioFlowDiagram_e00450` binds
    `BP_ScenarioFlowDiagram_e00305` via `SetRelatedFlowDiagram`, requests memory
    `e00450`, then waits for memory completion before writing `e00450`.
    `e00305` binds `OnLargePolyPlayed`. A callback with that scene's symbol calls
    `ScenarioFunctionLibrary:MigrateToPast` with the indirect `MigrateRule`.
    Completion writes `e00305`. Both completion and playback failure save the
    restore and respawn tag
    `St17_Base_Out_GameBP.BP_ScenarioPositionTag_e00305_end.Scenario.PlayerStart`.
    The saved target and the actual travel and return are separate observations.
*   **Successor scenes → memories → ending selector.** The four paired flow diagrams
    `e05500_e05600`, `e06700_e06800`, `e08200_e08300`, `e09000_e09100` request
    their memories after the first scene. A returned success reaches a memory-finished
    callback that writes the memory milestone. Separately, `Memory_e05600` checks
    `Boss_St07_Suc`, and has setter sites for `Boss_St07_Suc` and `Boss_St07_Ret`.
    Its other check uses `ReturnFlags[index]`; the array and current index decide the
    operand. In the Gaol selector, St07 `_Suc` true leads to tests for St09, St11 and St12
    `_Suc`: all true selects index 0 and a failed later test selects index 1. With St07
    `_Suc` false, all four `_Ret` tests must pass to select index 2; otherwise index 1.
    Preserve this branch priority when both families can read true. See
    [the three authored arena configurations](locations.md#the-final-boss). The placed
    `St15_Labo_Enemy.BP_BossAreaSelector_St15_84` has `BossAreaList` ordered
    `BP_BossArea_St15a_5`, `BP_BossArea_St15b_5`, `BP_BossArea_St15c_2`, so the
    three index results name concrete arenas.
*   **Endings → final Home Base → epilogue.** The Gaol arenas reference distinct ending
    flows after the shared `e10200` and first phase. `BP_ScenarioFlowDiagram_EndingAfter_2`
    sets `Last_Hideout = true` and saves the restore tag
    `Base01_Hideout_GameBP.BP_ScenarioPositionTag_end.Scenario.PlayerStart`.
    `BP_ScenarioFlowDiagram_e10800a` checks `IsAcquiredBloodCode(DA_BloodCode_Hades)`.
    The `e10800a` and `e10800b` flows write `e10800` and `e10800true` respectively.
    Each has a `Last_Hideout = false` setter and saves
    `Ex3_St05_City_SM_Area1.BP_ScenarioPositionTag_e10800.Scenario.PlayerStart`
    as a restore target. `BP_ExitFromBaseItem` has a separate path testing `Io_M1`
    through `Io_M8`. Live tests still need to establish when the engine uses each
    saved tag and which outcome persists.

### Reproduce the graph

1.  Set `GAME_DIR` to the install or game copy. Run `task story-audit GAME_DIR="$GAME_DIR"`
    and `task census-extract GAME_DIR="$GAME_DIR"` against that same input.
    The #12 rerun of the audit was byte-identical to #11. Read
    `DT_ProgressSymbol` from `local/census/tables.jsonl`. Keep each MainProgress row
    and its `LocalFlags` array in order. Use `placements.tsv` from `task census` for
    display names and `actors.jsonl` for map, actor class and properties.
2.  Expand each report asset's `calls` into one row per site. Preserve package path,
    function, logical package byte, callee and every named argument. Group by
    `Environment/<stage>`, `Cinematics/Scenario/<stage>` or the map owner. Keep
    common Blueprints, scene archives, memories and links in their own groups until a
    caller or placement resolves them. This query produces a flat source index.

    ```sh
    mkdir -p local/story-graph
    jq -r '
      .assets | to_entries[] | .key as $package | .value.calls[] |
      [$package, .function, .package_byte, .callee,
       (.arguments[] | select(.parameter == "Symbol") | .resolution),
       (.arguments | tojson)] | @tsv
    ' local/story-audit/report.json > local/story-graph/call-sites.tsv
    ```

3.  Join `BossDefeatSymbol`, Mistle `ARRIVED_FLAG` and scene references to their map
    and actor. For the loader and scripted trigger data, make an ignored copy of
    `tools/census`. In `ActorsOf`, use the class chain filter for names containing
    `Scenario`, `Door`, `Warp`, `Teleport`, `AssetLayout` or
    `BossAreaSelector`. Include `PropertiesOf` for owned `ConditionComponent` and
    `ScenarioStaterComponent` exports as well. Keep instance overrides over defaults
    using the census's existing merge. Write the alternate extractor's output under
    `local/story-graph` using the same Paks input and locked NuGet restore. The focused
    pass omitted `/ProcDng/` maps, which the standard census already covers for
    arena and Mistle evidence. It read 662 maps and emitted 1,255 records with zero
    load failures. The filter covers these classes only.
4.  Inspect the archived #11 text, or use `kismetdump.py` and `pakv4.py` from
    [codevein-coop at 9375e9d](https://github.com/eight8pac/codevein-coop/tree/9375e9d/tools).
    Point `STORY_TOOLS` to that pinned tools directory. The final arguments are
    package basenames without extensions. Choose them from the functions and loader
    classes above. Use a path fragment containing a slash if a basename is ambiguous.

    ```sh
    python3 -I "$STORY_TOOLS/kismetdump.py" "$STORY_TOOLS" "$GAME_DIR/CodeVein/Content/Paks" \
      BP_ScenarioFlowDiagram_e01300 BP_ScenarioFlowDiagram_e04500 \
      BP_ScenarioFlowDiagram_e00450 BP_ScenarioFlowDiagram_e00305 \
      BP_BossAreaSelector_St15 BP_ScenarioProgressLoader_Base01_Hideout \
      > local/story-graph/branches.txt
    ```

    Match functions and operands to the report. Follow branches, latent return
    offsets and named scene continuations before drawing a conditional edge. The
    textual decompilation's offsets use a different coordinate space from
    `package_byte`. A deferred teleport wait identifies a continuation. A field
    destination needs a tag, an explicit travel call or live evidence.

The census also identifies the physical link maps `St02_St05_GameBP`,
`St13_St01_GameBP` and `St14_St01_GameBP`. Their asset names and placement
owners establish where to look for passage gates. They provide no direction or
unlock rule on their own.

A literal `EvaluateExpression` operand is the exact expression text, possibly a
compound predicate. Native reads, authored condition components and per-placement
hold records can all be outside the bytecode target set. A `ScenarioActor:SetProgressFlag`
third operand is `Guest`; `ScenarioManager:SetProgressFlag` takes `Flag`.
Keep the 277 computed symbol operands as expression edges until their assignments
or data sources resolve them. Integer setter values remain expressions in the audit.
No classification of safe reordering follows from a static-only edge.

## Partner

Steam 1.53.93354, static, 2026-12-28 (#118): decoded from the stock paks, not observed in the
game. These calls fall outside the audit's progress targets. Reproduce them with the
`story_audit.py` decoder: replace its `PARAMETERS` with the `CharacterHelper` partner functions
below. Pass the parameter names from the Dumper-7 SDK. Then decompile the packages named here
with the pinned `kismetdump.py` (see [Reproduce the graph](#reproduce-the-graph), step 4). The
scan read all 82,074 package headers with no gaps. It found 73 calls in 26 packages.

| Callee (`/Script/Extensions.CharacterHelper`) | Calls | Parameters |
|---|---:|---|
| `SetBuddy` | 7 | `target`, `Type` (`ECharacterActionNPCType`) |
| `ResetBuddy` | 9 | `target` |
| `BuddyInstanceDestroy` | 4 | `target` |
| `BuddySpawn` | 2 | `target` |
| `RemoveBuddyVolatileSave` | 3 | `WorldContextObject` |
| `IsAlreadyBuddy` | 5 | `target`, `Type` |
| `GetBuddy` | 11 | `target` |
| `GetBuddyInstance` | 29, and 3 with an unresolved owner | `target`, `BuddyType` (`ECharacterType`) |

`ECharacterActionNPCType` numbers Louis 0, Yakumo 1, Io 2, Mia 3, Jack 4, Eva 5 and Oliver 6. In
the Dumper-7 SDK it goes on with variants: `MiaAngel` 7, `JackPast` 8, then `Lost`, `Another`,
`Another1` and `Another2` for each companion (9 to 32), and `Reserved` values from 33.
The menu uses 255 for no partner; the enum has no name for that value. The
[death trace](engine.md#natural-combat-and-npc-revive) read `GetBuddy = 255` in solo play.

**Ruined City Underground scenes.** Every Underground partner change comes from a scenario flow.

| Flow (`Cinematics/Scenario/...`) | Partner call | Condition in the flow |
|---|---|---|
| `Opening/.../BP_ScenarioFlowDiagram_e01203`, `e01206` | `ResetBuddy(player)` | none |
| `Opening/.../BP_ScenarioFlowDiagram_e01300` | `ResetBuddy` at `Start`, then `SetBuddy(player, 6)` (Oliver) after the scene and the `e01300` write | none; the playback-failure path skips the write but still sets Oliver |
| `St02_Underpass/.../BP_ScenarioFlowDiagram_e01500` | `ResetBuddy(host)` after the scene and the `e01500` write | only if `GetBuddy(host) == 6` |
| `St02_Underpass/.../BP_ScenarioFlowDiagram_e01700` | `SetBuddy(player, 0)` (Louis), then `SetGameProgress("DecideBuddy", true)` at `Start` | `IsServer`, `CheckNeedSetBuddy`: `Utility:GetRawClearCount == 0` and `DecideBuddy` false |
| `St02_Underpass/.../BP_ScenarioFlowDiagram_e01803` | `ResetBuddy(player)` at `Start` | none |
| `St02_Underpass/.../BP_ScenarioFlowDiagram_e01806` | `SetBuddy(player, 0)` at `Start`, before the scene and memory `e01900` | none |
| `St02_Underpass/.../BP_ScenarioFlowDiagram_e02000_e02100` | none; writes `GetBC_Kyosenshi`, `e02100`, `e02000` and saves the Home Base respawn tag | |

Two partners are therefore scripted. Oliver joins from `e01300` until `e01500` releases him.
Louis joins at `e01700` for Oliver's fight, `e01803` releases him, and `e01806` sets him again
for the vestige memory. No Underground flow releases him after that. The symbols do not reliably
show who set a partner. `e01300` sets Oliver even when its scene fails to play and skips the
`e01300` write. `e01700` and `e01806` set Louis at `Start`, before their scene writes its symbol,
and a failed playback skips the write. A failed `e01500` playback skips its write but still
releases Oliver. The [flag experiments](progress-flags.md) also saw Oliver stay an ally after a
flag-only jump made his release symbols read true. `e01700` skips Louis when the clear count is
not zero or `DecideBuddy` is set. `DecideBuddy` means Louis was chosen (see
[Partner choice](#partner-choice)), so that skip says nothing about a fight without him. The
[boss checkpoint spawn](bosses.md#oliver-lost-fight-and-the-boss-checkpoint-114) set
`DecideBuddy` 0 to 1, which matches `e01700` running there. A set flag shows that a setter or a
choice ran. It doesn't show who is the partner now.

These setters show where the story puts a partner. They do not show that the story or the fight
needs that partner. Nothing here proves a combat partner mandatory or optional.

**The native "no partner" choice.**
`UserInterface/CheckPointMenu/BuddySelectMenu/WDT_BuddySelectMenu` and
`Cinematics/Scenario/Common/Blueprints/Base/BP_ScenarioWithBuddyChangeFunc` use one `ChangeBuddy`
sequence. It masks input (`ChangeBuddyMask`) and requests a solid fade. For the "none" piece (255)
it calls `ResetBuddy(player)`. Then `ReserveDestroyBuddy` waits 0.5 s (`KismetSystemLibrary:Delay`)
and calls `BuddyInstanceDestroy(player)`. Choosing a partner calls `SetBuddy(player, type)`. Then
`ReserveSpawnBuddy` waits 0.5 s and calls `BuddyInstanceDestroy`, `RemoveBuddyVolatileSave` and
`BuddySpawn`. The menu outside a game field calls `ResetBuddy` or `SetBuddy` alone. Choosing Louis
also sets `DecideBuddy` (see [Partner choice](#partner-choice)). The menu offers each partner whose
`NPCHelper:IsEnableActionNPC(type)` is true. Home Base's `BP_Scenario_Base01_Mia_Menu` has its own
set and reset functions. The death trace saw `ResetBuddy` alone leave Louis's actor in the field
until respawn. The second call is needed.

**Scripted exceptions** (`cv::ClassifyPartner`). With `partner: none`, the mod leaves alone
any partner an Underground scene may have set. Oliver is always left alone: `e01300` sets him,
the menu offers him until `e01500` ([Partner choice](#partner-choice)), and his symbols are
unreliable. Louis is left alone until `e02100`, whatever `e01700`
and `e01806` read. These exceptions keep the vanilla state wherever the partner's source is
uncertain. They are not a finding that the scenes need these partners.

**Setting a partner aside** (`src/ap/partner.cc`). Any other partner, and Louis after `e02100`,
counts as chosen. The mod resets it with a native popup notice. After the menu's delay, it
destroys the partner's actor. It first checks the same player and actor, no partner set, no
`SetBuddy` call since the reset, the room still `none` and the field still the Underground.
Otherwise it looks at the partner again. The check runs when the character attaches or connects,
when the field settles again, and after any `SetBuddy` call. A hook on `SetBuddy`'s
implementation counts those calls and does nothing else. The check waits for the character's
attached Offline field and the grant safe point (`RequireAttachedField`, `cv::GrantReady`). It
does nothing unless the current field is the Underground. The field is known when
`AppFieldManager:GetCurrentField` and `FieldMetaInfoUtils:GetFieldAsciiName` name the same field
as the checkpoint table's field 1. The mod changes nothing with `vanilla`, without the key, with
an unreadable value, in the rig, outside the Underground or before the room's setting is known.

**Blocking the menu.** The menu is not changed or hooked, since its choices are Blueprint code.
A partner picked there is counted through `SetBuddy`. When the menu and its fade have closed, the
mod sets that partner aside as described above, with the notice. A pick of Oliver, or of Louis
before `e02100`, stays.

**What solo play is like** (expected from the above, not observed). On a first Underground run
with `partner: none`, the game plays as vanilla. Oliver walks with the player from the opening to
`e01500`. Louis joins at `e01700`, fights Oliver with the player and returns for the vestige
memory. The mod changes nothing in that run unless the player picks another partner at a Mistle.
The option takes effect when the player returns to the Underground after `e02100` with any
partner, Louis included, or picks a partner at a Mistle there. Then the partner leaves with a
notice. A character played offline before it connects keeps its partner until the setting
arrives. Areas outside the Underground keep vanilla partners.

**Live window W2** (Steam 1.53.93354, 2026-12-28, bf49608's cross build, #118). One Offline
window: generated room `a` with `partner: none`, fresh, on a disposable copy of the prologue save
`111-unbound-91a31d3fc6f9d391`. The character bound to slot 1 with 0 offline checks merged, and the
server saw no checks or items. The reads are the dev `partner` command.

*   **Hook.** The first tick logged "partner: hooked CharacterHelper:SetBuddy's implementation at
    0000000146189BA0" with 0 declaration errors. After the suite's reload it logged the same
    address again, still with 0 errors.
*   **Field detection.** In the prologue the read said `underground no`. After one `teleport 1 0`
    to the first Underground Mistle, it said `underground yes` once the field settled.
*   **No partner.** Both reads gave partner 255 (none), actor none and `e02100` 0, and no partner
    was on screen. The mod did not reset anything or show a notice.
*   **No calls.** Both reads counted 0 `SetBuddy` calls since the hook. `perf` showed the hook
    with no calls, and so did the suite's sample after the reload.
*   **First tick (#89).** The title's first tick was 64.6 ms. In the field, `task game-test` (run
    once, last) passed 15 of 16 suites. The performance suite failed on the first tick after its
    reload: 55.5 ms against 50 ms, over 501459 objects (types 24.6, members 2.8, hooks 27.6 ms).
    Both are recorded as measured, under #89, with no cause assigned and no retry.

The window did not show a partner being kept or set aside. No partner was present, and the menu
was not opened, since a pick needs a rest at a Mistle, which saves.

**After W2, not yet live.** Two fixes came from W2's review. Unit tests cover them; neither has
run in the game.

*   **Travel.** The check didn't run again when a field settled after travel. The tick skipped
    loading frames before the partner check, so a chosen partner brought into the Underground was
    looked at only after a `SetBuddy` call. A delivery test, red before the fix, covers this. The
    live check is a travel into the Underground with a chosen partner.
*   **Benchmark scope.** The performance suite runs the `SetBuddy` observer with a null target,
    which returns before the counter's increment. Its time covers that null path only. It is no
    evidence of what a counted `SetBuddy` call costs. Only real calls in `perf` show that.

**Live window W3** (Steam 1.53.93354, 2026-12-28, 82b065e's cross build, #118). It used the same
room (`a`, `partner: none`, fresh) and the same start as W2, on a fresh copy of the same save, with
the same reads in the prologue and after one `teleport 1 0`. Then came a native rest at the
Mistle, which saved the disposable copy.

*   **The menu.** The rest offered Level Up, Acquire/Inherit Gifts, Storage, Teleport, Switch
    Partner, Start Tutorial and Save and Return to Title Screen. Switch Partner listed Oliver,
    "Mia: White Ver." and None, with None checked. The cursor moved over all three. Oliver's piece
    fits his `!e01500` condition. Nothing in [Partner choice](#partner-choice) explains the Mia
    entry: Mia's row needs a clear or `e04900`, which this save lacks, and the rows read cover
    only types 0 to 6. Her type was not read, and she was not picked.
*   **One pick of Oliver.** Oliver spawned. After the menus closed, the read gave partner 6
    (story), actor `BP_ActionNPC_Oliver_C_0`, `underground yes`, `e02100` 0 and 1 `SetBuddy` call
    since the hook. The mod did not reset anything or show a notice. This is the story exception
    in `none`; a `vanilla` room is expected to give the same result, which this window doesn't show.
*   **A real call.** `perf` before the suite showed "hook CharacterHelper:SetBuddy: 1, mean 600
    ns, worst 600 ns, 0 over 10.0 us". This is the only measurement of a counted call.
*   **The suite's null path.** In `task game-test` (run once, last) the benchmark gave 1000 calls,
    mean 16 ns, worst 100 ns. That is the null target only (see above), not a counted call.
*   **First tick (#89).** The title's first tick logged types 20.9, members 4.6 and hooks 35.5 ms,
    and `perf` gave 61.6 ms for that load. The suite passed 15 of 16 suites: the
    performance suite failed on the first tick after its reload, 53.6 ms against 50 ms (502402
    objects; types 24.5, members 2.8, hooks 25.8 ms). After the reload: 0 declaration errors and
    the hook at the same address. It is recorded as measured, under #89, with no cause assigned
    and no retry.

The rest set only the game's own flags (`St02_Underpass_GameBP.BP_CheckPoint_Start`,
`JAF_Gauntlet8`). The server saw no checks or items. W3 did not test travel, a revisit, setting a
partner aside, or `none` against `vanilla`.

**Live window W4** (Steam 1.53.93354, 2026-12-28, the same cross build as W3, #118). Two
matched rooms, run one after the other. Both came from seed 79012, so they share the seed name
60093394692345760402 and the placements; the generated YAML differed only in `partner`. Each
room started from its own fresh copy of the same save. Each copy was hash-checked and chosen
Offline. Each start had the same reads as W3: in the prologue and after one `teleport 1 0`, both
gave partner 255, 0 calls and `underground no`, then `yes`. The `Connected` packet in each server's
transcript carried the room's `partner` (`vanilla`, then `none`). Each character bound to slot 1
with 0 offline checks merged, and neither server saw checks or items. In each room, a native rest
at the first Underground Mistle opened Switch Partner, which listed Oliver, "Mia: White Ver." and
None. "Mia: White Ver." was picked once.

| | `vanilla` | `none` |
|---|---|---|
| `SetBuddy` calls | 1 | 1 |
| Type and role | 7 (`MiaAngel`), chosen | 7, chosen, with the menu open; 255 (none) about 5 s and 20 s after it closed |
| Actor | `BP_ActionNPC_MiaAngel_C_0`, at about 5 s and 20 s | the same actor with the menu open; none after it closed, and gone from the screen and the HUD at about 20 s |
| Notice | none seen | not observed (see below) |
| Real call in `perf` | 300 ns | 400 ns |

*   **What this shows.** Mia's entry is type 7, `MiaAngel`. Her pick goes through `SetBuddy` and
    is counted. The `none` room set her aside and the `vanilla` room kept her, from the same
    start. In `none`, the outcome came only after the menu closed, which matches the check
    waiting for the grant's safe point (no menu). That is the code's design, not a timing that
    was measured.
*   **What it doesn't show.** The set-aside path logs nothing, and nothing traced the game's
    calls. So the window shows the outcome (type 255, no actor), not that `ResetBuddy` and then
    the delayed `BuddyInstanceDestroy` ran in that order. Whether the destroy ran, or the game
    removed the actor after the reset by itself, is also unknown.
*   **The notice, not observed.** Two screenshots taken right after the menus closed still showed
    Mia, with no popup. The next look was the read at about 5 s, and the popup lasts 3 s. The
    planned burst of one screenshot a second for 10 s was not taken. The popup's absence is not
    evidence, and its presence is unverified. After the pick in `none`, the field menu showed the
    game's own "You acquired a new voiced phrase." No screenshot shows whether `vanilla` showed it too.
*   **First tick and queue (#89).** At the title, R1 logged types 21.9, members 4.5 and hooks
    35.3 ms over 331427 objects, and R2 logged 20.9, 5.8 and 35.5 ms. `perf` gave 62.3 ms
    (`vanilla`) and 62.9 ms (`none`) for the load. The queue's worst tick was 9.0 and 9.5 ms, with
    3 and 4 job steps over the budget, the longest 8.3 and 8.9 ms (Archipelago events). They are
    recorded as measured, under #89, with no cause assigned. There was no game-test, since W3 ran
    it on the same binary, and no retry.

W4 did not test travel or a revisit with a chosen partner, a load or title return after the
set-aside, or Louis. The travel fix (above) is still covered only by its unit test.

**Status:** partial. W2 to W4 showed the hook installed and reinstalled, the Underground
detected and not detected before it, no partner and no calls in a first-run start, one menu pick
of Oliver counted once and left alone, and "Mia: White Ver." (type 7) counted once, kept in
`vanilla` and set aside in `none` once the menu closed. Live checks are still needed for these
points:

*   The field names match at Home Base and in the City.
*   The notice is shown when a partner is set aside (not observed in W4; the development log's
    popup line now shows the call was made, not that it was seen).
*   Which calls removed Mia's actor: the reset, then the delayed destroy, or the game after the
    reset. W4 saw only the outcome; the development log now shows whether the destroy was called
    or the actor was already absent.
*   Why the menu offers "Mia: White Ver." on this save, which [Partner choice](#partner-choice)
    doesn't explain.
*   The set-aside holds after a load, travel, a title return and a revisit. Travel into the
    Underground with a chosen partner, and a title return and Continue with the partner still
    in the save, are covered only by unit tests.
*   What a first run with `none` looks like, and whether `e02100` is written on the normal path.
*   Whether the menu offers partners in the Underground before `e02100`, as
    [Partner choice](#partner-choice) predicts. Check the entry, the `Single` piece and the
    partner pieces separately.
*   Whether Oliver's and Louis's scenes, dialogue and fight work without them. This would
    narrow the exceptions, and it is a separate decision. A vanilla control needs no mod action.
    Two copies of an Underground save from an ordinary Mistle each enter the arena and lose
    once. One then picks "no partner" at the Mistle. Both re-enter. Compare scenes and progress:
    `e01803` and its write, `e01806`, `Boss_St02`, the Berserker Core, `e02000`/`e02100`, the
    Home Base respawn, travel, a cold Continue and the partner after each. Not the combat. This
    tests a retry, not the first fight.

A hot reload between the reset and the destroy leaves the actor until the next respawn.

**After W4, not yet live** (#118). A development build (`CVAP_DEV`) now logs each native call of a
set-aside, so the next window can answer the two W4 questions from the log, not from screenshots; a
release build logs nothing new. The lines record calls, not their effect. Right after `ResetBuddy`
returns, the mod logs "called ResetBuddy for partner N (partner: none)"; after the popup call
returns no error, it logs "called the partner notice popup". A failed popup logs its error once and
leaves the reset and the delayed destroy as they were. When the delayed destroy is due, it logs
"called BuddyInstanceDestroy for the set-aside partner": the native returns nothing, so the line
doesn't show that the actor went. When the destroy is not called, it logs why, from the reading at
that moment: "the partner's actor was already absent" (same player, no actor: the game took it out
after the reset) or "the partner, player or field changed since ResetBuddy". A popup line shows only
that the call was made, not that the popup was seen. Delivery tests cover each line, a failed popup
and an actor already absent at the delayed destroy included, and a title return and Continue of a
save that still holds the chosen partner: the partner is set aside again, with a second notice, and
a saved Oliver stays. The live check is the same with a quit after the set-aside and no native save.

### Partner choice

Steam 1.53.93354, static, 2026-12-28 (#118). Read from the paks with the repository's pak reader and
the pinned `kismetdump.py`, from the exe with `objdump`, and from the sequences with the pinned
CUE4Parse in an ignored copy of `tools/census`. Nothing here was observed in the game. The addresses
are this build's.

*   **`DecideBuddy` is set, never cleared.** Its only writers are `e01700`
    (`SetGameProgress("DecideBuddy", true)` at `Start`) and the menu's Louis choice
    (`ScenarioActor:SetProgressFlag(self, "DecideBuddy", Guest = false)`). The exe has no
    `DecideBuddy` string. `SetProgressFlag`'s implementation calls the same setter as
    `AppSaveManager:SetGameProgress`'s exec function, with the value fixed at 1, and only on the
    host when `Guest` is false. Its exec function is at `0x140B3F8D0`, the shared setter at
    `0x1407C88B0`. The Home Base talks `louis_talk_normal29_0010` and `_0020` call
    `ChangeBuddy(0, "DecideBuddy")` for Louis, or set `RefuseFellow`. `DT_ProgressSymbol` groups
    the two as `St02_Louis`.
*   **Whether the menu's partner entry is enabled.** `WDT_CheckpointMenu.SwitchBuddyChange`,
    retail (`EPackageEdition::None`), disables it in tutorial mode, in hideouts and in fields with
    a `SpecialNPCType`. It also disables it while `RawClearCount==0&&e01500&&!DecideBuddy`, and
    enables it otherwise. On a first run it is off from `e01500` until Louis is chosen, the first
    time being at `e01700`'s `Start`. Which fields count as tutorial mode wasn't traced.
*   **Which partners the menu offers.** `WDT_BuddySelectMenu.SwitchSelectableBuddy` shows a
    partner's piece only if `IsEnableActionNPC(type)` is true. That native reads
    `GEngine.GameSingleton` (offset 0x268), then `AppGameSingleton.ActionNPCBindInfo` (0x38). It
    calls the evaluator that `AppEvaluationFormulaAnalysis:ExecuteEvaluationFormulaAnalysis`
    also calls (`0x1404188A0`). `DA_ActionNPCBindInfo` holds one condition per partner, so the
    native presumably evaluates that string (the only condition string in each row):

    | Partner | Condition |
    |---|---|
    | Louis | `ClearCount>0\|\|RawClearCount>0\|\|DecideBuddy\|\|e01700` |
    | Oliver | `!e01500` |
    | Yakumo | `ClearCount>0\|\|RawClearCount>0\|\|e02300` |
    | Io | `ClearCount>0\|\|RawClearCount>0\|\|Buddy_Io` |
    | Mia | `ClearCount>0\|\|RawClearCount>0\|\|e04900` |
    | Jack | `ClearCount>0\|\|RawClearCount>0\|\|e09200` |
    | Eva | `EvaWillAccompany` |

*   **The "no partner" piece** (`Single`). No Blueprint code hides or disables it. Its widget
    default and whether it can be chosen weren't read.
*   **Louis absent on a retry.** After the first arena entry, `DecideBuddy` is true and the
    entry is enabled. A "no partner" choice at a Mistle then calls `ResetBuddy`, and on the next
    entry `e01700`'s `CheckNeedSetBuddy` is false. So in the paks, Louis stays away on a retry.
    Whether `e01700`'s `Start` runs again on re-entry wasn't traced: #114's respawn went through
    `OnStartPhase1BySkipPrePhase1`. This is a retry after a lost fight, not the first fight.
    `e01806` sets Louis again at its `Start` whatever was chosen.

On a first run, then, the game itself allows "no partner" before `e01500` (Oliver's piece) and
after `e01700`'s `Start` (Louis's piece), but not between the two. `e01700`'s `Start` puts Louis
at the arena intro: `BP_BossArea_St02` plays `e01700` and `e01803`, and no Mistle comes between
the intro and the fight.

### Scene casts

`DT_ScenarioLargePoly` maps each scene to its sequence:

*   `e01700` plays `Sequence_e01700_Master` from 0 to 44.9 s.
*   `e01800` and `e01803` share `BP_ScenarioSequencePolyActor_e01800`. `e01803` plays
    `Sequence_e01803_Master`, which is the `e01800` shots from 0 to 59.1 s.
*   `e01806` plays `Sequence_e01806_Master`, the same shots from 58.4 to 94.1 s.

Every Louis in those shots is a spawnable `BP_Louis_Cinema`, made by the sequence from its own
template, with his own `BP_TemporaryWeapon_Louis`:

*   `e01700`: shots 0080, 0100, 0120, 0130 and 0170.
*   `e01803`: 0010, 0020, 0040, 0080, 0085, 0090 and 0120.
*   `e01806`: 0120 to 0220.

Io and Oliver are spawnables in the same way. The only possessable character is the player's
`BP_PlayerMale_Cinema`. No binding names an ActionNPC or the partner. The masters' event tracks
fire only `ResetDynamics` and captions. The table's `Buddy_Louis` is an `AdditionSymbol` of
`e02300` at Home Base.

The limits of this:

*   Static bindings don't show that a scene plays correctly without a field partner. They show
    only that its Louis isn't the partner's actor.
*   The native scene playback, which hides field characters, wasn't traced.
*   The flows still set Louis as the field partner around the scenes.

## Open

*   **#118, partner.** Run the live checks under [Partner](#partner) on disposable Offline
    saves: a first Underground run, a revisit with a chosen partner and a `vanilla` room.

*   **#13, prologue and Home Base.** Compare a normal pre-Oliver clear with an
    identical Entrance slot that advances only `Boss_St02` or `Reached_St05`. Record
    Oliver's buddy/arena state, `e01806` / `e01900` playback, the boss Mistle hold
    record, actual Berserker and Core grants, and the Home Base respawn before and after
    a cold Continue. The prior experiments predict a flag-only jump will diverge.
*   **#13, level 30.** From the same pre-branch save, finish the City, Trenches and Pit
    sequences, swapping Trenches and Pit order on the second copy. Inspect Home Base
    before and after the last of `e02800`, `e03500`, `e04300`. Test whether actual
    `e04500` playback and `e05100` change the Cathedral approach and first Mistle
    separately from teleport access.
*   **#13, Cathedral and Ashen Cavern.** Compare entering the Cathedral with the
    usual sequence, skipping Memories of the Player, and checkpoint travel on an
    earlier save. Record the two arenas, `e05600` return, forced partner state, and
    whether Ridge entry and its successor still work. In Ashen Cavern, compare writing
    `St10_DoorOpen` to running the special-poly flow and reloading the level. Record
    the actual door collision and the next field's entry. Compare the separate
    `e07200` door and the Ridge–Crown door keyed by `e08700`.
*   **#13, endings and side areas.** Compare three disposable Gaol baselines with
    all `_Suc`, mixed outcomes and all `_Ret`. Observe the chosen arena, phase
    changes, reward timing, ending write, Home Base return and `e10800true` with or
    without Io restoration. Separately test a Depths map at early and late story stages,
    a DLC unlock and a Tower clear across Mistle rest and cold Continue. Treat a loaded
    checkpoint, a completed sequence and a persisted result as distinct observations.
*   Resolve the remaining native or indirect operands as each experiment needs them.
    The live area and Mistle classifications belong to #13.
