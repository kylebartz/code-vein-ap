# Prior art

What exists already. First checked 2026-12-21; the community section was redone 2026-12-22 after
a GitHub search turned up far more than the first pass (which had concluded that there was no
public SDK and no sign UE4SS works: both wrong). Commits are the ones read.

## Our own

*   `notes-2025.txt`: class names and call flows from hooking ProcessEvent (see
    `research/README.md`).
*   2025 IDA database (kept locally, not in git): IDA's automatic analysis only. Its names are
    string labels (`aUobject…`) and exported Wwise symbols; the type library holds IDA's defaults.
    No engine function was named by hand (`ProcessEvent`, `SpawnContents`, `ItemComponent` don't
    appear), so a fresh Ghidra analysis supersedes it.

## Native mods (closest to ours)

*   **[PolarWizard/CodeVeinFix](https://github.com/PolarWizard/CodeVeinFix)** (MIT, `188cf64`,
    2025-02): the ultrawide fix. A small ASI loaded by Ultimate ASI Loader as `winmm.dll` (same as
    our development setup): pattern-scans the exe, patches two byte sequences (pillarbox, aspect
    ratio) and mid-hooks the FOV with safetyhook. Shows that plain byte signatures in the main
    module work on this build despite Denuvo. Its approach (work from `DllMain` on a thread, own log
    file) is what our hot-reload contract replaces.
*   **[eight8pac/codevein-coop](https://github.com/eight8pac/codevein-coop)** (MIT, `9375e9d`,
    2026-12-10, active): seamless co-op. A C DLL with MinHook detours (`native/coopnative.c`, ~8k
    lines, addresses fixed for Steam 1.53.93354, each target checked against 16 bytes) plus three
    UE4SS Lua mods. By far the deepest public research on the game's internals; its findings are
    written up in
    [cranebeaker/coop-anything `games/code-vein`](https://github.com/cranebeaker/coop-anything/tree/main/games/code-vein)
    (`0d47b393`). What matters for us:
    *   **Exe:** no ASLR (fixed addresses); Denuvo relocated function bodies, leaving a 5-byte `jmp`
        at the original address into a large `.code` section with ordinary compiler output. No RTTI.
        Pak v4, unencrypted, zlib.
    *   **UE4SS works** (v3.0.1-1181 `experimental-latest`) with `HookLoadMap = 0` (`1` crashes at
        the first map travel). It can hook only native UFunctions; Lua hooks on
        `FieldTriggerBase: IsAuthorization`, conversation functions and `CheckGameProgress` froze or
        crashed the game, while native detours of the same functions were stable.
    *   **Save and story:** story state is string flags (`UAppSaveManager::SetGameProgress`,
        `UGameProgressFlagTable` `BoolMap`/`ValMap`, ~2,000 entries). Main story order is
        `DT_ProgressSymbol`'s MainProgress rows (195 symbols,
        `mods/CoopProgress/main_progress.txt`). Item and weapon **pickup flags are `IAF_…` and
        `WAF_…`**; vestiges are `IAF_BloodCrystal_…`. Each area's layout is chosen from the flags by
        `ScenarioProgressLoader` (`ReloadProgress` reapplies them). Saves:
        `%LOCALAPPDATA%\CodeVein\Saved\SaveGames\<account>\` (`-userdir` is ignored).
        `AppSaveManager:SaveASync(ctx, -1)` writes the save.
    *   **Granting** (tested): `CharacterHelper:GetItemOrWeaponOrJinkaku` (any article),
        `UpdateWeaponInventoryInfo` and
        `UpdateJinkakuInventoryInfo(pawn, article, count, degeneration, grind, false)` (with the
        game's pickup message), `AcquireBloodCode(pawn, article, true, false)` (not during a
        cutscene; the `Get_<X>BC` flag alone does nothing), `CharacterHelper:GainItem`,
        `HumanContextComponent:Client_AddExp(n)` (haze). `ItemComponent:RPCClient_GainItem` crashes
        with a weapon article.
    *   **Checks:** `BossAreaBase:MulticastGainRewards` carries the area, its defeat symbol and four
        reward lists, once per phase (`IsLastPhase`); chests are `ItemChestBase.SpawnItemInfos`,
        with `ChestBase.ChestState` 0 closed, 2 opened; ground items (`AFieldTriggerItemBase`) have
        a `HoldState` flag and a save event; they can be spawned as drop-style copies
        (`BeginDeferredActorSpawnFromClass`, `SetDropItem(true)`, `FinishSpawningActor`).
    *   **Other:** Mistle teleport is
        `CheckPointUIComponent:RequestPlayerSpawnToCheckPoint(FieldID, PointIndex)` (a fresh spawn),
        Home Base is FieldID 0 on a separate map; `CharacterHelper: RequestPlayerTeleport`; deaths
        go through `CharacterHelper:RequestTryExecuteDeath`; online state is the byte at
        `AppSessionManager + 0xE08` (`ERescueSignalState`). Iterating objects that are still loading
        caused the `BitArrayIndex` assert: skip objects with loading and pending-destroy flags.
    *   **Tooling** in `tools/`: pak v4 reader, Kismet call and argument finders,
        `progresssymbols.py`, exe scanners (callers, writes to a global or member, vtables, exec
        thunks), headless Ghidra scripts. The [story audit](story-order.md) adapts the read-only
        pak and Kismet tooling with its MIT notice.
*   **[mcirish3/CodeVeinFXCore](https://github.com/mcirish3/CodeVeinFXCore)** (2026-11): a thread
    scheduling DLL loaded as an `x3daudio1_7.dll` proxy; picks up UE 4.18's debugger-only thread
    names. Another proxy that works on this game.

## Community tools

*   **[RoeanAigis/CodeVein-SDK](https://github.com/RoeanAigis/CodeVein-SDK)** (`fea9662`, 2025-01):
    a Dumper-7 SDK of the game (engine string `4.18.3-0+Shift-310DEV-CodeVein`) as a 7z.
    `ProcessEvent` is vtable index `0x3F`. A cross-check for our own dumps; it's generated from the
    game, so it stays out of this repository (keep copies in `local/`).
*   **[Ishmahl/Code-Vein-Manual](https://github.com/Ishmahl/Code-Vein-Manual)** (`4a3b6ab`,
    2026-03): an Archipelago **Manual** world for Code Vein (the player enforces the rules by hand).
    771 locations with descriptive names and their vanilla items, 278 items, regions in story order
    with the Depths behind their maps, invented area-access items ("Winter Survival Gear", "Climbing
    Gear") and Regen Activation/Extension Factor counts as difficulty logic. The best starting point
    for location names and regions. No license file.
*   [AmionSky/cvmodtool](https://github.com/AmionSky/cvmodtool) (GPL-3.0): builds content mods with
    a stock **UE 4.18** editor into `~mods` paks. Its `extensions` module (by SkacikPL) partly
    reconstructs the game's `/Script/Extensions` module (enums, `UCharacterHelper` signatures).
    [Dolton20/CodeVein-Modkit](https://github.com/Dolton20/CodeVein-Modkit) and
    [CodeVein-BlueprintLoader](https://github.com/Dolton20/CodeVein-BlueprintLoader) do the same for
    Blueprint mods (a level of actors loaded at start).
*   [Code-Vein-Tool-Hub](https://github.com/Code-Vein-Tool-Hub): QueenIO (data-table library on
    UAssetAPI, UE 4.18), Ishtar (merges data-table mods), Project-Queen (data-table editor). Useful
    for reading the item and article tables.
*   [Leftn/CodeVein-Teleport-CheatEngine](https://github.com/Leftn/CodeVein-Teleport-CheatEngine):
    Cheat Engine table (speedrun teleports) with AOB signatures for health, Ichor, current item,
    weapon and veil. Cheat Engine table "Code Vein v1.2" by Foxoverload on
    [GamePressure](https://www.gamepressure.com/download/code-vein-cheat-table-v12-mod/zf14b3e).
*   [SethClydesdale/code-vein-builder](https://github.com/SethClydesdale/code-vein-builder): a build
    planner whose data lists weapons, veils, Blood Codes and gifts with names.
*   [GameData-by-Darkbblue/CodeVein](https://github.com/GameData-by-Darkbblue/CodeVein) (Chinese):
    mechanics notes, area routes, and v1.53 data PDFs.
*   Clanzion's **Party Randomizer 2** ([Nexus 409](https://www.nexusmods.com/codevein/mods/409)):
    pak mod randomizing enemies, bosses and companions. The only other randomizer; not Archipelago.
*   "Ultra Plus for Code Vein" ([Nexus 808](https://www.nexusmods.com/codevein/mods/808)) ships
    UE4SS. Pak mods go in `CodeVein/Content/Paks/~mods`; DLL mods use proxy DLLs in
    `CodeVein/Binaries/Win64` (`winmm.dll`, `dinput8.dll`, `dsound.dll`, `x3daudio1_7.dll` all
    seen).
*   UEDumper supports UE 4.19+ only; Dumper-7 covers 4.18.

No Archipelago integration of Code Vein exists other than the Manual.

The game's EULA forbids reverse engineering and modifying its code and assets; keep the project
to interoperability (a randomizer client) and never redistribute game files.

## Game facts from guides (2026-12-22)

Used by `docs/scope.md`; verify in the game before relying on them.

*   **Sequence breaks** exist: an early Cathedral of Sacred Blood skip, an "Ornate Key and Shoddy
    Key skip" ([video](https://www.youtube.com/watch?v=6VrOEKV23EA)), and any% routes that skip
    Memories of the Player and the final journey ([2019
    notes](https://www.scribd.com/document/461376297/Copy-of-Code-Vein-Any-Speedrun-Notes),
    [speedrun.com guides](https://www.speedrun.com/codevein/guides/ualto), which refuse automated
    fetches).
*   **Partner**: can be dismissed at a Mistle or with "Stop Partnering" at Home Base; guides say no
    area forces a partner ([Fextralife](https://codevein.wiki.fextralife.com/Companions)).
*   **Shops**: Coco sells consumables in limited stock that grows with the story, and unlimited
    Ichor Blends at 500 trading points; Murasame adds some weapons and veils to her stock once
    found; Shang trades Old-World Materials for trading items
    ([SegmentNext](https://segmentnext.com/2019/09/27/code-vein-merchants-locations-and-inventory-guide/),
    [Fextralife: Trading Items](https://codevein.wiki.fextralife.com/Trading+Items)).
*   **Gifts**: learned at a Mistle for haze once the Blood Code is owned; some are locked until a
    vestige of that code is restored by Io (vestiges come as a Core and Parts A–D); exclusive gifts
    can't be mastered ([Fextralife: Vestiges](https://codevein.wiki.fextralife.com/vestiges),
    [Fextralife: Gifts](https://codevein.wiki.fextralife.com/Gifts)).
*   **Endings** depend on how many Successors' vestiges are restored (none: Heirs; some: To
    Eternity; all, plus the Eos vestiges: Dweller in the Dark)
    ([Fextralife: Endings](https://codevein.wiki.fextralife.com/Endings)).

## Location lists (2026-12-24)

Read for the census (#72, `research/locations.md`); each was summarized and counted, and the
lists the census reads are kept under `local/census/community/`, never committed.

*   **Archipelago Manual**
    ([Ishmahl/Code-Vein-Manual](https://github.com/Ishmahl/Code-Vein-Manual), `4a3b6ab`,
    2026-03-26): its apworld's `data/locations.json` has 771 locations; by their names,
    578 ground items, 58 chests, 29 bosses, 8 enemy drops and 98 others (NPC gifts, quest steps,
    invasions, Bloodsprings, the starting gear). Each name is `<area>, <landmark> (<vanilla
    item>)`; three close the parentheses with `_`, and a few misspell an item ("Hunted Vestige",
    "Harmona Vestige", "Ichor Concetrate"). No DLC Depths.
*   **Fextralife's wiki**, all loaded:
    [Locations](https://codevein.wiki.fextralife.com/Locations) (16 main areas, 12 Depths, 3 DLC
    Depths), [Bosses](https://codevein.wiki.fextralife.com/Bosses) (21, one flat list),
    [Depths](https://codevein.wiki.fextralife.com/Depths) (18 with the Tower of Trials' three),
    each area page (`https://codevein.wiki.fextralife.com/<Area+Name>`: an item list without
    counts, and a walkthrough that gives them), each Depth's page (`Depths:<Name>`),
    [Vestiges](https://codevein.wiki.fextralife.com/Vestiges) (vestiges and their parts by area;
    the page is long and was read in part) and
    [Key Items](https://codevein.wiki.fextralife.com/Key_Items).
    Dried-up Trenches, Cathedral of the Sacred Blood and Gaol of the Stagnant Blood gave a 404
    under `+`-joined names and loaded as `Dried-Up_Trenches`, `Cathedral_of_The_Sacred_Blood` and
    `Gaol_of_The_Stagnant_Blood`. Its Home Base page says it is based on the network test.
*   **Left out**: [Fandom](https://codevein.fandom.com/wiki/Ruined_City_Underground) (404) and
    [PowerPyx's vestige guide](https://www.powerpyx.com/code-vein-all-vestige-locations/), which
    refuses automated reading (402), as speedrun.com does; and a
    [Steam community guide](https://steamcommunity.com/sharedfiles/filedetails/?id=1873427186),
    asked for as a third source on Map: Zero District, which answered three tries on 2026-12-24
    with 429 (too many requests).
