# Research

*   `notes-2025.txt`: original notes from the 2025 attempt (class names, item/pickup/chest/drop
    call flows observed by hooking ProcessEvent, player components, goals). Verbatim.
*   `prior-skeleton.md`: what the 2025 client skeleton depended on.
*   `prior-art.md`: existing Code Vein mods and tools (native mods, the co-op mod's findings, SDK
    dump, Archipelago Manual) and what our old IDA database held.
*   `locations.md`: the census of every location and article from the game's files, matched with
    the Manual's and Fextralife's lists; the key of each location kind and the article ID (#72).
*   `engine.md`: the exe's layout (Denuvo stubs and re-encoded bodies), and the signatures and
    layouts of GObjects, the FName pool and ProcessEvent.

Planned: `symbols.json` (named functions/types, importable into Ghidra).

## Studying the game

Findings come from the game's own files and from the running game. Neither is ever committed:
work on copies in the ignored `local/` folder and record what you find here as text.

**The build.** Steam, version 1.53.93354, the only one targeted so far. Its exe,
`CodeVein/Binaries/Win64/CodeVein-Win64-Shipping.exe`, has SHA-256
`8fa550fe00a8c28c8947a9511128c21924860be0bb4ebf5a09b8a6cf50e0e172` (checked on our install;
the mod tells builds apart by the PE header, `engine.md`). Every finding names the build it was
checked on.

**Game files for static work.** Copy the exe and `CodeVein/Content/Paks/*.pak` into
`local/game/`, keeping that layout, and write the version and the exe's SHA-256 into
`local/game/VERSION`: `task game-copy GAME_DIR=<install folder>` does both (`task game-id` only
names the build). Known builds are listed in `tools/game_files.py`.

**Before opening the exe** (details in `prior-art.md`):

*   No ASLR: the image always loads at its preferred base, so addresses are stable within one
    build. Record findings as signatures or reflection paths anyway
    ([tracking](../docs/tracking.md#research-notes)).
*   Denuvo moved many function bodies: the original address often holds a 5-byte `jmp` into a
    large `.code` section of ordinary compiler output. Follow the jump; match signatures on the
    body, not the stub.
*   No RTTI: name classes through UE reflection (an object dump) rather than the exe.
*   A full disassembler auto-analysis of this exe takes long; analysing the functions you need is
    usually enough.

**Exploration tools.** None are part of the mod; use them to find things, then record the
finding here.

*   Object dump / SDK: [Dumper-7](https://github.com/Encryqed/Dumper-7) supports UE 4.18; write
    its output to `local/`. A public dump exists
    ([RoeanAigis/CodeVein-SDK](https://github.com/RoeanAigis/CodeVein-SDK); `ProcessEvent` is
    vtable index `0x3F`).
*   UE4SS (live object browser, Lua console): v3.0.1 `experimental-latest` works with
    `HookLoadMap = 0` in `UE4SS-settings.ini` (`1` crashes at the first map travel). Hooks on
    Blueprint-defined functions don't register, and Lua hooks on some functions Blueprints call
    froze the game: explore with it, don't design around its hooks. Remove it before testing the
    mod.
*   Cheat Engine tables with signatures for health, Ichor and inventory exist (`prior-art.md`).
*   The co-op mod's tools (`eight8pac/codevein-coop`, `tools/`, MIT): a pak reader, a Blueprint
    bytecode decompiler, exe scanners, a minidump reader.

## Research map

Every topic the scope ([docs/scope.md](../docs/scope.md)) depends on, and how far we know it.
Statuses and how to update this table: [docs/tracking.md](../docs/tracking.md#research-status).
"Co-op" is the co-op mod's findings and "Manual" the Archipelago Manual, both in `prior-art.md`.
"Issue" is the GitHub issue working on it (`#20`–`#24` are the planning issues of M4–M8, split
later).

### Engine

| Topic | Status | Known so far | Open | Needed by | Issue |
|---|---|---|---|---|---|
| GObjects, FName pool signatures | verified | [engine.md](engine.md): signatures, stock 4.18 layouts, checked live; rechecked per build by the in-game suites (`task game-test`) | | M0 | #1 |
| `ProcessEvent` | verified | [engine.md](engine.md): body signature, vtable `0x3F` stub, hooked live; `AActor` overrides the slot, so calls go through the vtable | | M0 | #1 |
| Native function pointers via reflection | verified | [engine.md](engine.md): `UFunction` layout (not stock: `Func` at `0xB0`); the mod calls `GameplayStatics:GetPlayerCharacter` and `AIDataManager:OnPlayerDeath` by name; the game's C++ calls the implementation, not the thunk, so hooks go on the implementation, found by a pattern inside the thunk; a member function's thunk calls it through the vtable, read from the bound class's default object ("Hooking a member function": `ItemComponent:RPCServer_GainItem` hooked, `MulticastGainRewards`'s slot found) | an interface function's implementation (the thunk adds the interface's offset first) | M0 | #3, #60, #62 |
| Exe layout (Denuvo stubs, no ASLR, no RTTI) | verified | [engine.md](engine.md): stubs in `.xtls` jump to bodies in `.code`, re-encoded (no stock MSVC signatures); signatures go on bodies | RTTI not rechecked | M0 | #1 |
| Object iteration safety (load guard, first tick) | verified | [engine.md](engine.md): the co-op flag set, dumps through a loading screen without an assert | | M0 | #2 |
| Game-thread hook for a task queue | verified | [engine.md](engine.md): engine object's vtable slot `0x4D` (`AppGameEngine::Tick`), survives hot reload (in-game suites `tick`, `reload`) | | M0 | #4 |
| Game thread at the cold title | verified | [engine.md](engine.md#game-thread-at-the-cold-title): the existing engine Tick hook runs at the cold Offline title menu before a save loads, 60 a second on the main thread with the title's `ReceiveTick` calls, from a late attachment and on through Continue (stock trace); the mod's logs put its first tick before `SaveLoaded`; the title menu's owners and their teardown at Continue | the screens before the title menu (the log's frame counter suggests ticks), a hot reload at the title | M3 | #102 |
| Containers (`TArray`, `FString`, `TSet`, `TMap`) | verified | [engine.md](engine.md): UE 4.18's layouts, and reflection's map layout, read live on `UGameProgressFlagTable`'s maps (`BoolMap` 1,950 entries) | a removed slot not seen live (unit tests only) | M1 | #60 |
| The mod's cost in the game | verified | [engine.md](engine.md): frames 16.7 ms at a Mistle with the mod in, its tick work 1.3 us, the first tick 100 to 136 ms, then 24.5 to 28 ms after #66 (one walk, default objects from `UClass+0xF8`, prefetched; before the load at a start, the screen unproven, #102), the queue's 2 ms per tick holding 50 ms of bulk work to frames under 34 ms, `IsDying`'s observer 33 ns over about 10,600 calls a second (the hook was removed in #68), no walk of the object array after the first tick , the flag journal's hooks 159 ns a write, a pass over the table 368 us every 5 s, tick work 6.2 us (#6), the item hook's observer 20 ns over 1,000 idle calls and the first tick 32.3 ms after a reload with it, from 31.2 ms, 33.5 ms with #63's group too (#62) | #7's other hooks to be measured as they land | M1 | #65, #66, #67, #6, #62 |
| Enums (`UEnumProperty`, `TEnumAsByte`, `UEnum` names) | verified | [engine.md](engine.md): `Enum` at `+0x78` of an `EnumProperty` (its underlying property at `+0x70`), at `+0x70` of a `ByteProperty`; names stored `ECharacterDownType::Prone`; `ECharacterDownType`, `EArmamentDegenerationBuildType`, `EFieldTriggerChestState` read live; the mod declares the first two | | M1 | #63 |
| Blueprint classes' lifetime | verified | [engine.md](engine.md): a level's `_C` classes load seconds after the first tick and after `SaveLoaded`, leave at the return to the title and at a garbage collection; the item, chest and boss ones add nothing the observers read | travel between areas | M1 | #63 |
| Type dump vs the Dumper-7 SDK | verified | [engine.md](engine.md): the mod's `dump` against the public SDK: every member offset, function flag and address the same; sizes differ only by Dumper-7's rounding | | M0 | #5 |
| D3D11 `Present` (fallback overlay) | none | | gaps left by native widgets | M6 | #22 |

### Game

| Topic | Status | Known so far | Open | Needed by | Issue |
|---|---|---|---|---|---|
| Player pawn and components | partial | component list (notes-2025); `cv::Player` finds it through `GameplayStatics:GetPlayerCharacter` on the game instance, a `HumanCommonBase` (`BP_Player_C_0`, live); a death replaces it with a new object, which `GetPlayerCharacter` then gives (engine.md, "The player character across a death"); live placements sit 40,000 units above the census in z, so dev approach points are offsets from a live anchor; `coin` and `heavy-axe-chest` verified in the game, a taken ground item's actor removed; `oliver-outside` verified on the ramp outside his west wall by the pawn's floor sweep and one guarded move, his arena unchanged; the walk there blocked by a Lost in the corridor north of Mistle 2, whose hits all passed `AppApplyDamage` → `ShouldTakeDamage` on the player (engine.md, "Positions and approach points") | a level change; the fog entry from `oliver-outside` and the unreflected pending start; invincibility ownership (#134) | M1 | #7, #60, #68, #134 |
| Progress flags (`UGameProgressFlagTable`, `SetGameProgress`) | verified | co-op: BoolMap/ValMap, `IAF_`/`WAF_`, story symbols; [engine.md](engine.md) ("The progress flags: setters and loads"): every setter ends in the table's own; the mod hooks `SetGameProgress` and `SetGameProgressInt` (`0x6D4FF40`, `0x6D50700`, by thunk pattern); a load copies the save in through the table's setters, a new game clears it with none; `AppFlowManager.CurrentFlowState` marks loads, the title and a new game; the journal reports changes, counts the Mistle's 60 rewrites as unchanged, and a pass every 5 s finds changes no hook saw; a ground item's pickup set `IAF_Expendables_NonEssential_9` through `SetGameProgress` in the tick its `ItemGained` came (#62) | which symbols are checks; `TempBoolMap`'s use | M1 | #6 |
| Effects of writing progress flags | verified | [progress-flags.md](progress-flags.md): the Coin remains, a later story symbol implies earlier ones, the loader reapplies NPC layout, a Mistle resets the sampled Depths boss flag, and a gift's flag does not grant the Blood Code | which full sequences survive a story jump | M1/R1 | #8 |
| Level item hold state | partial | [pickups.md](pickups.md): the component writes persistent `State=true` during finish on the sampled ground items | the serialized key, vestiges and other kinds | M1 | #7, #9 |
| Ground pickups | partial | [pickups.md](pickups.md): correlated results matched the census actor paths. Input exposed the path before the give. [Award boundary](pickups.md#award-boundary): the gain and its notice run inside the release's `ProcessInputButtonEvent`; a null article there kept the finish, the hide and the persistent hold with no article, count or flag, while UC4 and a later grant still gave it. [Ground replacement](pickups.md#ground-replacement) (#111): on Steam an outbound Add4 taken offline by an unbound character kept its animation and gave no article or notice; after a reload and a reconnect the server sent its item once, and later connections, the cold Continue's included, resent the check with no second item; a [second run](pickups.md#second-steam-run) refused the Coin while `extra_pickups` was unknown, with no gain, finish or check, but its notice didn't show (the popup always answers false, and the job retried); in [three later runs](pickups.md#notice-runs) a single call's text showed over the prompt in two, and the first showed an empty box (unexplained); an [acceptance run](pickups.md#acceptance-run) kept the refused Coin across a native save and gave an enabled Coin's offline `Found` once, reported once and never repeated; a [disabled Coin](pickups.md#disabled-coin-run) stayed vanilla (+1, no check or item; its notice not seen) | vestiges, broader playthrough; #111's live gaps: the first notice run's empty box, the disabled Coin's notice, UC4, the rig's Add4, a revisit, the `Found` feedback, a cancelled pickup, a busy session | M1/M4 | #7, #9, #110, #111 |
| Chests | verified | [chests.md](chests.md): completed opening and native spawn traced live; 57 placed item chests in the census; spawned contents are part of the chest check. [Reward boundary](chests.md#reward-boundary): the input release commits the opening; withholding at `SpawnContents` gave nothing, but the chest was closed again after cold Continue. [Award call](chests.md#award-call) (static, Steam exe): the spawned contents' release awards through one direct call to `GetItemOrWeaponOrJinkaku`'s body, which the mod guards for the replaced chest alone; live for `BP_ItemBox2_1139`: no award, notice or flag, `State` true and Opened after cold Continue (#113); without a config, a refused release at the chest input hook (0x6A1D6D0) left the chest untouched with its notice, and the mod's own grant went through while the chest was named (window 4); in [generated rooms](chests.md#window-5-2026-12-28-the-generated-rooms) the opening sent and confirmed `first_chest` (611002) once, a local Awake MJ018 came back as one grant after the server's receipt, an outbound one reached Script with nothing for Vein, and the input observer's 1000-call benchmark ran (182 ns mean; window 5) | serialized hold identity; live with the AP check: an opening logged offline and sent on reconnect, an interrupted opening, a cold Continue after the check, and the Heavy Axe as the chest's AP item | M1/M4 | #69, #112, #113 |
| Boss areas and rewards | partial | [bosses.md](bosses.md): the reward multicast checks the last phase; Oliver and a Swirling Flood miniboss each logged one reward event; the miniboss's defeat flag followed the award by 46 ticks; the host list is walked by the tail helper inside the same call; a lost Oliver fight calls `OnAbortByPleyerCharacterDeath` with no reward or defeat write, and a spawn at his boss checkpoint makes deaths respawn in the arena. In an assisted win, his single host row was withheld for one reward call, with Haze, `Boss_St02` and the `e01803` finish unchanged (#114). [locations.md](locations.md): 78 arenas, 75 unique defeat symbols; Gaol's three ending variants have none | ending signal and co-op grants; the Core, travel and a cold Continue after a withheld win, and the owned-weapon delta (#114) | M1/M4 | #70, #9, #114 |
| Boss mist wall entry (Seals) | partial | [bosses.md](bosses.md#oliver-the-entry-path-119), static only: Oliver's three walls pass a player through `BossWallBase:OnActorHit` or a second wall path, both only while the host overlaps the arena's `AreaActivate`, whose overlap runs unidentified helpers first that may activate the arena; `MulticastTryStartBossBattle` can stay pending; live, the west wall's position and a standing point on the ramp outside it, reached with the arena unchanged and no wall crossed (#134); later, a first on-foot approach from that point went 333 past the wall's centre with no mist or boss UI seen, no arena call logged (inconclusive) and the arena not read at the end (#114) | what starts a first entry, live order, activation before the wall, refusal with both wall paths covered, retry and re-entry (#119) | M4 | #20, #119 |
| Item granting and inventory | verified | [granting.md](granting.md): census asset paths, carried and stored counts, ability ownership, upgrade levels, idempotence, native notices and safe timing; the prologue's character keeps no grant, so deliveries wait; a [limited stack](granting.md#limited-stacks) refused live and held | storage cap, a live partial grant | M2/M3 | #14, #76, #18 |
| Blood Code grants after memories | third-party | co-op: granted after the memory, fails in cutscenes | how to suppress reliably | M4 | #20 |
| Vestige restoration | partial | [restorations.md](restorations.md): joined the restoration UI lookup with its same-tick reward, once per repair; 53 distinct census articles and memory symbols | #9 location key and broader playthrough | M1 | #71, #9 |
| Gifts (learning, locking, mastery and list UI) | none | | Identify the first mastery through proficiency or Awake materials, native prerequisites and reward display before investment | M2/M7 | #15, #130, #131 |
| Equipment (auto-equip) | none | | equip functions per slot | M7 | #16 |
| Regen factors | verified | [regen.md](regen.md): consumables raise separate levels when used. The native setters apply the levels directly for replay-safe grants. Both unused articles survived cold Continue; [delivery](regen.md#delivery) follows the room's option, both modes live through cold Continue | the cap hold live, stored factor persistence and effective values with regeneration passives | M1/M2/M3 | #10, #14, #17, #76, #18 |
| Shops (stock data, purchase, UI; Murasame found-stock) | partial | [shops.md](shops.md): native purchase and stable trader/product key, sampled Murasame WAF rule and Coco story gate | native UI and Coco trading thresholds | M1/M7 | #59, #23 |
| Mistles and teleport | partial | [progress-flags.md](progress-flags.md): `RequestPlayerSpawnToCheckPoint(FieldID, PointIndex)` verified between Home Base, Ruined City Underground and Ruined City Center; [locations.md](locations.md): 73 placed Mistles, 57 with an authored `ARRIVED_FLAG` | activation event, teleport list UI | M1/M8 | #8 |
| Partner dismiss and block | none | guides: dismissible, never forced | the functions; forced story segments | M4 | #20 |
| Online mode | partial | [engine.md](engine.md#network-mode-and-sessions): co-op: `SetSelectedAppNetworkMode`; SDK: `AppSessionManager:GetRescueSignalState` (`ERescueSignalState`), `IsOnlineMultiplay`, `GetOnlineOtherPlayerNum`; the mod requires Offline, `Idle` and no other player for grants, binding changes and check reports, keeping pickup evidence; live in Offline: quiet at the title, Continue, return and reload, and a synthetic refusal held a report and a delivery, released once after a reload | Online, rescue and co-op values; forcing Offline at the title; refusing rescue and joining with a notice; a notice for a held check | M4 | #117, #20 |
| Death (solo) | verified | [engine.md](engine.md#detecting-the-players-death): solo lethal combat enters `IsDying`. One `AIDataManager:OnPlayerDeath` call at the fade queues one `PlayerDied` for combat and fall deaths. An NPC revive produces neither | cause extraction and DeathLink integration | M1/M7 | #10, #68 |
| Save format and binding storage | verified | [save.md](save.md): character save guards write the library binding in `ValMap`; 4,096 bytes survived cold Continue, and a GameData-only restore rolled back both effects and receipts; a legacy character switch clears the carrier to zero. [First-save verification](save.md#first-save-completion) attached in the first field and recovered the same ID on Offline Continue after an interrupted development reload; [a held Found item at 4,096 bytes](save.md#delivery-budget) survived a native save and cold Continue; [completed, older and stopped-before-save loads](ap-test-rig.md#save-reconnect-and-rollback) matched their bindings | a stop during the file write; releasing a held Found item at full capacity | M3 | #17, #74, #75, #18, #96, #76 |
| Story order (R1) | partial | [story-order.md](story-order.md): cooked bytecode inventory and static area graph with scene branches and authored arenas | unresolved operands and live area classification | R1 | #11, #12, #13 |
| Notices and dialogs (pickup message, `DialogBase`) | partial | [granting.md](granting.md): field pickup notices, Blood Code acquisition dialog and Haze HUD indicator; [native-ui.md](native-ui.md): the field indicator's popup and `OpenGeneralYesNoDialog`, which reports to its caller's `DialogListenerInterface`; custom popup text and a No/Cancel decision shown live, and a refusal's popup over a pickup prompt (#111) | the decision's text and listener; coexistence with acquisition dialogs | M3/M4 | #90, #91 |
| Native widgets and UMG | partial | [connection-ui.md](connection-ui.md#title-screen-label): a passive `TextBlock` spawned in a menu's widget tree, styled from a sibling's font and color, added to its canvas and removed with `RemoveFromParent` across reload and unload; [native-ui.md](native-ui.md#the-live-window): a composed `HitTestInvisible` feed in the viewport never took focus beside movement, a prompt and the field menu, and stayed on the title after a quit (nothing in the game removes it; the mod must); one field indicator per session | feed removal at the title, unload and hot reload, travel, cutscenes, controller | M3 | #90, #100 |
| Load menu save labels | partial | [save.md](save.md#load-menu-labels): the native list shows every slot, no field verifies eligibility before a load; Continue's target is read-only; display-only labels in `Text_PlayerName` and Continue rerouted to Load (`SetSelectedMenuPiece`) shown with supplied labels; loading wrote nothing | verified per-character labels from the runtime; untested live: an unbound mod character, loading a damaged slot, a list without an eligible character | M3 | #93, #99 |
| Title screen label | verified | [connection-ui.md](connection-ui.md#title-screen-label): `TitleMenuBGTop` (`WDT_TitleBG_C`) through `UIHelper:GetUIManager`, a native `TextBlock` on its canvas styled from the version bar's `RomVersion`; cold launch, return to title, reload and unload left one label or none; menu input unchanged | | M3 | #100 |
| Connection menus | partial | [connection-ui.md](connection-ui.md): cooked dispatch, empty mount/remove across title and field, field focus, read-only and masking, forward Tab between two edit boxes | live form, focus, cancellation, reconnect and teardown | M3 | #97 |
| Ground and chest prompts | partial | [pickup-ui.md](pickup-ui.md) recorded vanilla `Pick Up` and `Open` and a display-only text experiment. The prompts stay vanilla. Its [presentation matrix](pickup-ui.md#reward-presentation-matrix) separates when each source may reveal a reward from how each reward shows: the item notice (equipment with its level, four rows per 5 s page, overflow newest first, no input of its own) and the Blood Code dialog (blocks movement and grants, one Enter), live; local, acknowledgment, incoming, outbound and remote actions; a path for #107 and #123 | boss, shop, Gift and restoration presentation; sound; the null notice (#111) | M4 | #91, #126, #127 |
| Archipelago chatbox | none | | HUD feed, filtering, history and input | M3 | #92 |
| Synthetic articles and run-time textures | none | | whether run time is enough | M3/M4 | #91, #20 |
| Microsoft Store build | none | | install, save path, binary | later | |

### Data and tooling

| Topic | Status | Known so far | Open | Needed by | Issue |
|---|---|---|---|---|---|
| Libraries and language level | verified | [libraries.md](libraries.md): C++23, `std::expected`, own Win32 wrappers, hand-coded decoding, doctest, generated tables, `std::format` logging (applied, #45); MinHook vs safetyhook on the exe's 213,849 functions and at run time; safetyhook applied and checked in the game (#45); the host's hook safety fixes checked in the game (#55); its call guard accepts the mod's hooks in the game (#56); a CI-only move (#64) | | Code quality | #36 |
| Pak format | third-party | co-op: v4, no encryption, zlib | | M5 | #21 |
| Ruined City Underground checks | verified | [checks-rcu.md](checks-rcu.md): all 38 placements, the scripted Bloodspring and Core, hold-record keys, actual rewards and reloads | on-disk encoding and checks outside RCU | M1 | #9 |
| Level placements (items, chests, bosses, Mistles, shops) | partial | [locations.md](locations.md): CUE4Parse reads all 797 maps (`task census-extract`): 849 placements by area and kind, the 12 unique enemy drops (`DropProgressSymbol`) included; other drops are weighted random pools | run-time identity outside RCU | M5 | #72, #21 |
| Item and article tables, game text | partial | co-op: `locres.py`; QueenIO table types; [locations.md](locations.md): 1,394 articles with their English names (`Game.locres` under each string table's namespace); the article ID is the asset path (`ArticleID` collides on 56 articles) | the item table's rows (#21) | M1 (census), M3, M5 | #72, #73, #21 |
| `DT_ProgressSymbol` (story line) | third-party | co-op: `main_progress.txt`, 195 symbols | | R1 | #11 |
| Location list and names | partial | Manual: 771 locations, regions; [locations.md](locations.md): 634 of the Manual's 644 item and drop locations matched to a placement, the 64 placements it lacks (DLC Depths, Tower of Trials, …) listed | the locations no level places (quests, gifts, shops, restorations); our IDs, DS3-style names | M1 (census), M3, M5 | #72, #9, #73, #21 |
| Versioned Underground preview catalog | verified | [shared-data.md](shared-data.md): stable ID and key pairs, separate Awake MJ018 placement keys and deterministic outputs for three consumers, verified with packaged world generation; [two generated rooms](ap-test-rig.md#generated-rooms) gave the mod its articles and Add4 check and matched the tracker; on Steam Add4, UC4 and the enabled Coin each reported its own ID, also offline across a reload, and a disabled Coin nothing (#109) | in-game reports for the chest and Oliver; the Coin's refusal while `extra_pickups` is unknown, live (#111) | M3/M4 | #73, #77, #78, #79, #109 |
| Building paks from sources | none | | writer choice (UAssetAPI, CUE4Parse, own) | if needed | #21 |

### Archipelago

| Topic | Status | Known so far | Open | Needed by | Issue |
|---|---|---|---|---|---|
| Client library contract | verified | game-mod-libs `archipelago/SPEC.md`, [Found hold probe](ap-test-rig.md#holding-an-own-world-item) and `e64ae13`: [held Found items by location, version 1 and 2 bindings and their 4,096-byte budget](save.md#held-found-budget); [live delivery](ap-test-rig.md#game-delivery) on `e64ae13`. Pinned now: `5aa6765`, whose sessions share the network library's process-wide state, set up by the first and released by the last (after its socket); its tests and the mod's run on it, and in the game a reconnect, a hot reload and a cold Continue's reconnect each resent and absorbed without a second item ([acceptance run](pickups.md#acceptance-run), #111) | fault paths the library can't inject (#76) | M3 | #98, #76 |
| Local delivery rig | verified | [ap-test-rig.md](ap-test-rig.md): real MultiServer, indexed receipts, and live offline check sync through reload and reconnect, and [game delivery](ap-test-rig.md#game-delivery) through save, reconnect, rollback and the [extended rooms](ap-test-rig.md#extended-rooms); [generated rooms](ap-test-rig.md#generated-rooms) from the packaged apworld | | M3 | #19, #75, #76, #18, #79 |
| Remote checks | partial | [MultiServer 0.6.8](ap-test-rig.md#remote-checks) checked our locations during play and while disconnected through `!collect` and `!release`; in a [generated room](ap-test-rig.md#generated-rooms) `!collect` matched the tracker and granted nothing, live and after a reconnect | safe reward suppression | M3/M4 | #79, #95 |
| PopTracker pack | verified | [poptracker.md](poptracker.md): installed ZIP and both variants, room snapshots and replay in PopTracker 0.36.0; [live generated rooms](ap-test-rig.md#generated-rooms) matched the server and the apworld's reachability; [check state](poptracker.md#check-state-128): completion separate from reachability with word, shape and colour, no reward counters, reconnect, seed change and unknown data in PopTracker 0.36.0; [map](poptracker.md#map-129): drawn from the game's map meshes (repeatable extraction and bundle), door gaps, five markers against the floor, the ZIP from the bundle alone in manual and room views | marker approach not walked for #129; ladder facing; #124's further positions | M4 | #78, #79, #128, #129 |
| Dark Souls III world (reference) | verified | options, names, missables, shop prices (scope) | | M5 | |
| Archipelago logo and image terms | verified | `data/icon.png` MIT; website branding all rights reserved (scope) | | M6 | |
