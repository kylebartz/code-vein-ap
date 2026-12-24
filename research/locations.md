# Locations and articles: the census

Every location and every article of the game, from the game's files and from the community's
lists, and the key that identifies each kind game-wide (issue #72). Checked on Steam 1.53.93354,
2026-12-24, from the paks alone (no game run). The run-time side of each key is #9's to confirm.

## Method

*   **The files**: `task census-extract` (`tools/census/`, CUE4Parse 1.2.2 with its
    `GAME_CodeVein` profile) mounts the 12 paks: 227,081 entries, 214,803 files once the 12,276
    that a `_P` patch pak repeats are counted once (loading gives the patch's). It reads all 797
    maps, the 1,459 `DA_` assets and the 281 `DT_` tables, with no failure, in about 4 minutes.
    From each map it keeps the actors placed in a level whose class chain (Blueprint classes up to
    the first native one) reaches `FieldTriggerItemBase`, `ChestBase`, `ItemChestBase`,
    `BossAreaBase` or `CheckPointBase`, or that hold `ItemArticle`, `SpawnItemInfos` or
    `BossAreaRewards`: 994 actors. An actor's properties are the ones its package stores over its
    Blueprint classes' defaults (each class default object, the most derived last), since a
    package stores only the values that differ from the default. English names come from
    `Content/Localization/Game/en/Game.locres` under each string table's namespace (CUE4Parse's
    `LoadLocalization` finds no culture in this game: "'en' is not a valid culture").
*   **Kinds** (`tools/census.py`): a ground item is a `FieldTriggerItemBase` with an article, and a
    vestige one whose article is under `Items/Category/BloodCrystal/`. Left out: `FTLostExp` (the
    haze a death leaves), and the 157 trigger actors whose only article is the placeholder their
    Blueprint base class gives (`BP_FieldTriggerItemBase`'s default `ItemArticle`, `DA_ItemHeal`),
    which every placed item sets for itself. 155 of them are the game's messages
    (`PriorityType` Message: chairs to sit on, signs, Home Base's New Game Plus and exit
    triggers); the other two are Home Base event triggers that give a Blood Code through their own
    `GainBloodCode`: `BP_FieldTriggerItemEvent_Base01_BNF1` the Harbinger's
    (`DA_BloodCode_Senkusha`, behind the flag `BNF_PreOrder_BloodCode01`) and `BNF2` Astrea's
    (`DA_BloodCode_Astraia`, behind `BNF_MiaAngel_BloodCode01`). A boss area is a miniboss when
    its defeat symbol has `_Sub` or it is `bNotGoal`.
*   **Areas**: from a map's name, its first part (`St02_…` is Ruined City Underground, also
    `St02_St05_Exit_GameBP`; `PDFixed09_…` is the Depths: Den of the Dead). The main areas were
    named by the vanilla items each map folder shares with the Manual's regions (the best region
    had 23 to 40 items in common, the next at most 12); the Depths by their keys and vestige parts;
    the three DLC Depths, which the Manual lacks, by their Core Fragments (Fextralife).
*   **The community** (`research/prior-art.md`, "Location lists"): the Archipelago Manual's 771
    locations, and Fextralife's area pages as a list of 282 lines (area, item, separate pickups,
    ground or chest) for the 16 main areas. Each list is matched to the placements per area by
    vanilla item: the same name and kind first, then the same name, then a similar name (a typo,
    or a Depths weapon named with its degeneration, "Heavy Axe Fortification").

## Counts

837 placements: 552 ground items, 77 vestiges, 57 chests, 34 bosses, 44 minibosses, 73 Mistles.

| Area | ground | vestige | chest | boss | miniboss | Mistle |
|---|---|---|---|---|---|---|
| Ruined City Underground | 27 | 0 | 6 | 1 | 0 | 4 |
| Ruined City Center | 25 | 9 | 4 | 1 | 0 | 4 |
| Howling Pit | 28 | 9 | 4 | 1 | 0 | 4 |
| Dried-Up Trenches | 30 | 3 | 4 | 1 | 0 | 3 |
| Cathedral of Sacred Blood | 43 | 4 | 6 | 1 | 1 | 8 |
| Memories of the Player | 30 | 0 | 4 | 1 | 0 | 3 |
| Ridge of Frozen Souls | 28 | 5 | 4 | 1 | 0 | 5 |
| Ashen Cavern | 23 | 8 | 3 | 1 | 0 | 4 |
| City of Falling Flame | 32 | 6 | 3 | 1 | 0 | 3 |
| Crown of Sand | 26 | 6 | 1 | 1 | 0 | 3 |
| Crypt Spire | 27 | 7 | 1 | 1 | 1 | 2 |
| Provisional Government Outskirts | 32 | 1 | 1 | 1 | 0 | 3 |
| Provisional Government Center | 44 | 1 | 1 | 1 | 0 | 2 |
| Gaol of the Stagnant Blood | 0 | 0 | 0 | 3 | 0 | 1 |
| Home Base | 2 | 0 | 0 | 0 | 0 | 1 |
| Tower of Trials I, II, III (each) | 1 | 0 | 0 | 1 | 1 | 2 |
| Tutorial, Training (each) | 0 | 0 | 0 | 0 | 0 | 1 |
| 12 Depths of the base game | 128 | 9 | 15 | 12 | 33 | 12 |
| 3 DLC Depths | 24 | 9 | 0 | 3 | 6 | 3 |

Each Depth has 7 to 17 ground items, 0 to 3 vestiges, 0 to 2 chests, one boss and 2 to 4
minibosses (`local/census/report.md` per Depth).

**Articles**: 1,394 (668 items, 9 DLC items, 1 healing item, 224 weapons, 108 Blood Veils, 51
Blood Codes, 333 gifts); 96 of them have no English name (NPC and test articles, named in
Japanese).

**Tables that name an article**, which are no placements: 14 shop tables of 527 rows
(`STR_TradeItemInfo`: Coco, Murasame, Davis, Eva, Io, Jack, Louis, Mia, Yakumo, the weapon and
gasou shops, …) with their 257 trade sets; `DT_VestigeToMemoryResidue`, 53 rows, one per
vestige Io restores (the restorations' count); `DT_PresentBox`, 9; 14 Depths tables of 35 rows
(`ProcDngItemTable`: an article, a count, a weight and a difficulty range, the Depths' random
reward pool, so not checks); co-op rewards, 30.

## Keys

What each candidate gives across all 837 placements and 1,394 articles (the requirements:
`docs/scope.md`, "What is a check"):

| Candidate | Collisions | Verdict |
|---|---|---|
| **Actor path**: the map's package and the actor's object name (`St02_Underpass_GameBP.BP_FieldTriggerItem_Add1`) | none | unique on all 837 in this build (the level is the map's file name, without its folder: two maps of one name in different folders would collide, and none do); the key for ground items, vestiges and chests |
| The actor's name alone | 120 names on 529 placements | not unique (`BP_FieldTriggerItem1` is in many levels) |
| `HoldStateFlagName` | set on none of the 837, their Blueprint defaults included | not a key: each actor keeps its hold state in its own `HoldState` component |
| The vanilla article's `ArticleFlagSymbol` (`IAF_`, `WAF_`, `JAF_`) | 73 symbols on 479 placements (`IAF_BuildUp_EnhanceWeapon_2` on 10) | not a key: the flag is the article's (set the first time it is had), not the placement's |
| `BossDefeatSymbol` | none, on 75 of 78 boss areas | the key for bosses and minibosses |
| A Mistle's `ARRIVED_FLAG` | none, on 57 of 73 | 49 are the actor path, 8 the editor label the actor was placed under (`St05_City_GameBP.BP_CheckPoint2` for the object `BP_CheckPoint2_482`), and the 14 Depths entrance Mistles, Fiery Oblivion's and the tutorial's have none: an authored string, so the actor path is the Mistles' key too |

*   **Ground items, vestiges and chests: the actor path.** It is in the files, has no collision,
    and holds no address or run-time number. It is stable as long as the level isn't re-cooked
    with its actors renamed, which an update could do; nothing in the files is safer, since the
    pickup flags are per article. Seen at run time as the actor's outer level and name; #9
    checks that this is what the game's hold state and the mod see.
*   **Bosses: `BossDefeatSymbol`** (`Boss_St02`; `Boss_PDFixed09_Sub1` for a Depths miniboss), a
    progress flag the flag journal (#6) already reports. The exception is the Gaol of the
    Stagnant Blood's three boss areas (`BP_BossArea_St15a_5`, `St15b_5`, `St15c_2`): none has a
    defeat symbol and each gives one Argent Wolf King's Blade. They are likely one fight's
    variants (the Manual counts two bosses there: Skull King and The Virgin Born).
*   **Mistles: the actor path**; `ARRIVED_FLAG` where it has one is the flag the game sets.

**The article ID is its asset path** (`CodeVein/Content/Items/Category/BuildUpBc/
DA_Item_BuildUp_EnhanceBc_1`, the package an `ItemArticle` reference names): unique, what a
placement and a table reference, and loadable by name. The other candidates:

| Candidate | Collisions |
|---|---|
| The object name (`DA_Item_BuildUp_EnhanceBc_1`) | none, today |
| `ArticleID` (the name's string-table key, `Weapon_5010_NAME`) | 18 IDs on 56 articles: the NPCs' veils share GUID-like IDs, and gifts share one with their "Past" twins (`Bloodcode_Gift_0011_NAME` on `DA_RenketsuArticle_BloodGuard` and `…PastBloodGuard`) and with the DLC's enchantments |
| `ArticleFlagSymbol` | 17 symbols on 44 articles (colour variants `…_Col2`, NPC veils) |
| The English name | 19 names on 58 articles |

## Files against the guides

**The Manual** (771 locations: 578 ground items, 58 chests, 29 bosses, 8 enemy drops, 98 others:
NPC gifts, quests, invasions, the starting gear, Bloodsprings): of its 636 ground items and
chests, 626 match a placement in their area, 21 of them by a similar name; 1 differs in kind.

*   **The Manual only** (10): five quest items (Damage Report, Project Evaluation, BOR Parasite
    Report, Mission Directives, Red Mist Analysis) and the Berserker Vestige Core, which no level
    places (granted by script); Map: Zero District, which the Manual puts in the Outskirts and the
    files place in `St14_St01_GameBP` (the Center's prefix); three items whose placement in the
    files holds another item: Awake MJ109 in Ashen Cavern (the files: Condensed Loss Shard (S)),
    Old-World Materials in Memories of the Player (Condensed Loss Shard (L)), Awake MJ310 in the
    Rocky Ruins Depth.
*   **The files only** (60): the three DLC Depths (33 placements) and the DLC's link level in
    Crypt Spire (`St13_St01_GameBP`, 6: the three DLC Depths' maps, an Asclepius Vestige Core and
    Part G, a Pure Blood); four Pure Bloods in the Cathedral (`BP_FieldTriggerItem_PB3` to `PB5`,
    `FieldTrigger_Item_UC5`); the Tower of Trials' three RV Mastery items; Home Base's Enthralling
    Magazine and Map: Tower of Trials; the three placements above that hold another item than the
    Manual says (Map: Zero District, two Condensed Loss Shards); and nine more of a common item in
    six areas (Awake MJ018, Queen Iron, Queen Titanium, Camouflage, Harmonia Chrome, Charge
    Booster, Eos Vestige Part C, Misty Ruins Key 4, Ichor Concentrate).
*   **Kind**: the Manual's "Chest On Top Of Quad Monkey Level Room (Warrior Vestige Core)" is a
    ground vestige in the files.
*   **Bosses**: the Manual's 29 are the main areas' 15 and one per base-game Depth, plus Gaol's
    two; the files' 78 boss areas add the Depths' minibosses (33), the DLC Depths (9), the Tower
    of Trials (6) and Gaol's third variant.
*   **Enemy drops** the Manual counts (8: Rusted Sluice Key, Moss-Covered Key, a Regen Activation
    Factor, Depths keys) have no placement: the scope's enemy drops are not checks, so these need
    a decision (asked on #72).

**Fextralife** (282 lines, 338 pickups; three area pages first gave a 404 under the spelling the
Locations page links to, and were read under another): 325 match a placement and 1 differs in
kind (an Awake MJ109 the guide puts in a chest). Its 13 others are quest items (Project
Evaluation, BOR Parasite Report, Red Mist Analysis, Mission Directives, Threadbare Sleeping Bag,
Ash-Covered Dog Tag), keys that enemies carry (Rusted Sluice Key, Moss-Covered Key, Old Shutter
Key), Map: Den of the Dead under Ruined City Center where the files place it in
`St02_St05_GameBP` (the Underground's prefix, as the Manual has it), and a Vivifier, a Blood
Barrier Tonic and a Loss Shard (L) the files don't place. The files place 361 pickups its lists
leave out: they are partial (no Depths items, an item named once where it lies several times).

**Other counts**: the files' 77 vestige pickups are the scope's ~77; their 57 chests the
Manual's 58 less the Warrior Vestige Core; Fextralife's Bosses page lists 21 bosses, which are
the main areas', Gaol's and the DLC Depths'.

## Open

*   #9: in play, that a ground item's and a chest's hold state is saved under its actor path (or
    what the game uses instead), and what the mod sees for it at run time; that a Mistle's
    activation sets its `ARRIVED_FLAG`; and how the game records Gaol's boss.
*   The locations the files don't place (quest items, NPC gifts, the starting gear, the
    Berserker Vestige Core, Io's 53 restorations, shops) need their own keys: progress flags or
    the grant's call (#7).
*   Home Base's two Blood Code triggers (Harbinger, Astrea): neither guide lists them; the first
    is behind a pre-order flag. Whether either is a location is #9's or a play-through's to say.
*   Four Pure Bloods in the Cathedral and the extra items of seven areas: reachable, cut, or
    placed for a later visit (the Manual lists none of them); #9 or a play-through decides.
