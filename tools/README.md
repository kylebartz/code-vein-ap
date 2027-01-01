# Tools

Scripts that work on the game's files for research and for the shared tables: identifying a
build, reading paks and assets, extracting names. None of them is part of the mod. One checks the
mod's own sources instead (`source_checks.py`), and one the files copied from game-mod-libs
(`shared_check.py`).

| Tool | Task | Does |
|---|---|---|
| `ap_generated_room.py` | `task ap-generated-room AP_PYTHON=<venv Python> -- generate\|serve\|rehearse\|underground\|check\|collect\|status` | generates two-slot rooms from the packaged apworld, serves one and scripts Script, or rehearses #125's route and #124's data version 3 rooms on loopback ([below](#generated-rooms)) |
| `ap_test_rig.py` | `task ap-test-rig AP_PYTHON=<venv Python> -- smoke\|serve\|check` | runs a local Archipelago MultiServer and scripts the second slot for M3 delivery ([below](#archipelago-delivery-rig)) |
| `census/` (C#) | `task census-extract [GAME_DIR=<install or copy>]` (`task census-build` builds it) | reads the paks with CUE4Parse and writes `local/census/`: every placed actor that holds or gives something (ground items, chests, boss areas, Mistles: map, actor, class chain, position, properties), every article (asset, class, English name, properties) and every data table that names an article, as JSON lines; the map screen's meshes (`SM_Radar_AssetLayout_*`) as triangles and the placed doors, ladders and mist walls, for `radar_map.py`; plus `manifest.json` (counts, failures). Decides nothing; below, "The census" |
| `census.py` | `task census [-- --manual <file> --guide <tsv>]` | from the extract and the community's lists: placements per area and kind, each candidate key's collisions game-wide, and the community's locations matched to the placements per area by vanilla item; writes `local/census/report.md` and TSVs (placements, articles, collisions, mismatches) (`research/locations.md`) |
| `frida_bundle.py` | `task frida-bundle SCRIPT=<name>`, `task frida SCRIPT=<name> [PARAMS=<json>]` | bundles a script from `frida/` with the engine helper and the signatures into `local/frida/<name>.js`; `task frida` also attaches it to the running game (below, "Frida scripts") |
| `game_files.py` | `task game-id GAME_DIR=<install>`, `task game-copy GAME_DIR=<install>` | prints the build of an install (from the exe's SHA-256); copies the exe and paks into `local/game/` with a `VERSION` file |
| `game_test.py` | `task game-test [HOST_PORT=<host>:<port>] [-- --allow-skip]` | reloads the mod in the running game through the hot-reload host, sends `test` and checks its reply against `tests/game/suites.txt`: exits 1 on a failed or skipped suite, one missing or not listed, or no connection (README, "Tests") |
| `host.py` | `task host -- [-o <file>] <command> [HOST_PORT=<host>:<port>]` | sends one command to the hot-reload host (`status`, `reload`, `load`, `unload`, `log [lines]`; anything else goes to the mod, e.g. `engine`) and prints the reply, or writes it to a file with `-o`; exits 1 on an error reply or no connection |
| `loader_check.py` | `task release-candidate VERSION=<version>` | checks the winmm.dll release candidate's mod ZIP (#139): exactly the files in its `LAYOUT`, no development install, every export of `src/loader/winmm.def` forwarded to the system's winmm.dll and nothing else exported, by name or by ordinal alone, but the mod's contract, no import of winmm.dll, the version, no development command, every library's notice; with `--smoke`, the smoke folder's programs and its `case/winmm.dll` the ZIP's; exits 1 on any problem ([research](../research/release-loader.md)) |
| `pickup_icon.py` | `task pickup-icon` | stages or checks the [licensed pickup icon and import settings](../assets/README.md) and straight BGRA8 pixels in `local/pickup-icon/` using only Python |
| `pickup_texture.py` | `task pickup-texture` | writes the checked pickup icon as a cooked UE 4.18 one-mip `PF_B8G8R8A8` UI texture package (`/Game/CodeVeinAP/T_Archipelago`) in its own stored v4 pak, with `THIRD-PARTY-NOTICES.txt` (its MIT notice) beside it, into `local/pickup-texture/`; written from the format alone, no game file read. The build runs it with `--assets assets/archipelago --output` into its own folder and installs both files, so deploys and releases ship them ([research](../research/native-ui.md#a-texture-package-135)) |
| `radar_map.py` | `task radar-map [-- --build <build> --preview]` | draws each area of `poptracker/maps/*.toml` from the census's map meshes (floors, walls, stairs, Mistles, doors, ladders), places its checks' markers and writes a versioned bundle with each file's SHA-256 to `local/poptracker-maps/`, which `poptracker/package.py --maps` requires to ship the map ([research](../research/poptracker.md#map-129)) |
| `release.py` | `task package VERSION=<version>` (in `task verify`), `task release-check VERSION=<version> COMMIT=<commit>` | `assemble` writes a release's `SHA256SUMS`, `provenance.json` and `NOTES.md` beside its three downloads; `check`, the preflight, checks a staged set against the checkout alone (files, ZIP integrity and reproducible members, the DLL's version, the apworld's members, the pack's variant and whole tracker payload, checksums and provenance): exits 1 on any problem (README, "Releases") |
| `saves.py` | `task saves`, `task save-backup SAVE_SET=<name> [NOTE=…]`, `task save-restore SAVE_SET=<name>` (`SAVE_DIR=` off Windows) | lists, makes and restores named copies of the `SaveGames` folder in `local/saves/`; a restore keeps what it replaced as `_previous` (README, "Test saves") |
| `sdk_diff.py` | `task sdk-diff [DUMP=<file>] [SDK=<Dumpspace folder>]` | compares the mod's type dump (`task host -- -o local/dump/types.txt dump`) with a Dumper-7 SDK's `Dumpspace` JSON (default: the first under `local/sdk/`): types, supers, sizes, member offsets, functions' flags, addresses and parameters, enum values, through Dumper-7's renames. Prints a summary and writes the differences to `local/dump/sdk-diff.txt` |
| `shared_data.py` | `task shared-data` (in `task verify`) | validates the reviewed catalog, writes the 34-check catalog's three consumer tables to `build/shared-data/` ([contract](../data/README.md)); `-- --preview` writes the five-check test fixture, with `preview_data.h`, to `build/preview/` |
| `shared_check.py` | `task source-checks` (in `task verify`) | checks that each file listed in `shared.txt` is byte for byte game-mod-libs' at the pinned commit (the copy CMake fetched); exits 1 on a difference or a missing file |
| `source_checks.py` | `task source-checks` (in `task verify`) | checks the mod's sources for the types clang-tidy can't ban: no `std::thread` (only `std::jthread`), no file streams outside `src/dev/`. Exits 1 on any problem. The markers (`NOLINT`, `std-exception`) are game-mod-libs' shared check, configured by `markers.toml` |
| `sigscan.py` | `task sigscan [GAME_DIR=<folder or exe>]` | checks every signature in `src/build/internal/build/signatures.inc` against an exe (default `local/game/`): one match, the section, and the RVA it resolves to, against the one recorded for the build; an implementation's pattern is searched in its thunk at the RVA recorded for the build, as the mod does, and a member function's (`kVtable`) entry read from the vtable recorded for it (`CVAP_VTABLE`). Exits 1 if any fails |
| `story_audit.py` | `task story-audit [GAME_DIR=<install or copy>]` | inventories progress calls and their argument expressions in cooked packages. Writes `local/story-audit/report.json` (below, "The story audit") |
| `trial_evidence.py` | `task trial-evidence -- LOG --inventory COUNTS.json --apworld PATH` | checks a fresh [focused Underground trial](#focused-underground-trial-evidence) against the development log and three manual inventory readings |
| `underground_trial.py` | `task underground-trial AP_PYTHON=<venv Python> -- plan\|rehearse --apworld build/apworld/codevein.apworld [--seed 140114]` | generates the focused #124 trial room (both slots Coin off, Seal off, no partner) from the data version 3 package, checks it against the catalog (Vein's C, C5, R3, UC5, UC7 and veil chest send only to Script; Script's lowest bundle, map and veil for Vein) and prints the game sheet, future evidence the loopback does not prove; `rehearse` plays those six checks, a ledger checkpoint and the three deliveries in scripted order on a pristine loopback server and compares each receipt and both ledgers with the oracle (seed 140114, the generated-room search's first full match) |

Run a tool through its task, or directly with `python -E -s tools/<tool>.py --help` (`python3` on
Linux and macOS).

## Focused Underground trial evidence

Use the [seed 140114 trial](../research/ap-test-rig.md#focused-underground-trial-124)
with a new character and a fresh room. Record one uninterrupted run in the development
host log. Use the original file so repeated captures cannot duplicate events. Save
the displayed room, explicit consent and server ledgers separately. The log proves
neither the room seed nor the player's choice.

Count these articles before the first pickup, at the checkpoint after all six checks
are confirmed but before Script sends anything, and after all three deliveries. Avoid
other gains or spending these items during the trial. Save a JSON object with keys
`before`, `checkpoint` and `final`. Each value is an object mapping all six article
names to their observed nonnegative integer counts.

| Target | Article | Expected change at checkpoint | Expected total change at end |
|---|---|---|---|
| C | `DA_Item_Expendables_Recovery_1` | 0 | +5 |
| C5 | `DA_Item_GameSystem_Milestone_1` | 0 | 0 |
| R3 | `DA_Item_BuildUp_EnhancePlayer_1` | 0 | 0 |
| UC5 | `DA_DungeonKey_1` | 0, absent from the start | +1 |
| UC7 | `DA_Item_GameSystem_ReturnCp_2` | 0 | 0 |
| Blue Hounds chest | `DA_JinkakuArticle_Drape2` | 0 | +1 |

```sh
task trial-evidence -- local/trial/mod.log --inventory local/trial/counts.json --apworld build/apworld/codevein.apworld
```

A pass requires the verified first save, a fresh binding to AP slot 1 with zero merged
checks, six withheld awards with journal evidence, six sends in the trial order and one
confirmation per check. Only then may the three live grants arrive in order.
A `SaveUnloaded`, `SaveLoaded` or `NewGame` journal event between the verified first save
and the final grant interrupts the trial. The tool
reports `double` for an apparent extra award, `lost` for a pickup without a reported
check and `unknown` for inconclusive evidence. It exits 1 unless every target is
`withheld` and the run passes. Omit `--inventory` for diagnosis only. A missing
`ItemGained` line cannot rule out an award, particularly for a veil.

## Archipelago delivery rig

The rig uses the real Archipelago 0.6.8 MultiServer and a fixed two-slot fixture for #18.
The fixture's embedded data package represents stand-in Code Vein items and locations.
Use Python 3.13 and install the pinned headless dependencies in a virtual environment.
From the worktree root on Linux or macOS:

```sh
git clone --branch 0.6.8 --single-branch https://github.com/ArchipelagoMW/Archipelago.git local/ap-test-rig/upstream
git -C local/ap-test-rig/upstream checkout --detach 54803be064fc7e80c4628777ed0b46a9390f255f
python3.13 -E -s -m venv local/ap-test-rig/venv
local/ap-test-rig/venv/bin/python -I -m pip install -r tools/ap_test_rig_requirements.txt
task ap-test-rig AP_PYTHON=local/ap-test-rig/venv/bin/python -- smoke
```

On NixOS, `nix shell nixpkgs#python313 -c python3.13 -E -s -m venv local/ap-test-rig/venv`
can supply the rig interpreter, and `nix develop -c task …` can supply Task. On Windows,
use `py -3.13 -E -s -m venv local/ap-test-rig/venv` and
`local/ap-test-rig/venv/Scripts/python.exe` in the remaining commands. The tool can also run
directly with the venv's `python -E -s tools/ap_test_rig.py --help`.

Use a dedicated Archipelago checkout at the path above. MultiServer writes its own
logs and may report unavailable optional worlds or the missing native speedups. The test
room uses the embedded data package and the pure Python fallback. The harness writes a
fresh fixture and a network transcript into `local/ap-test-rig/run-*/` on each launch.
It binds only IPv4 loopback, asks the OS for a free port by default, and disables server
saves. The smoke test prints the effective port and receipt tuples, checks the own-world
scout and acknowledgement, reconnects `Vein`, compares its received list, and shuts down
the server. It needs no Code Vein install.

### Drive delivery for #18

Use `serve` instead of `smoke` with the same task and interpreter. Keep it running in one
terminal and pass the printed port to the other commands. To request a predictable
port, use `serve --port 38281`.

| Setting | Value |
|---|---|
| Endpoint | `ws://127.0.0.1:<printed port>` |
| Seed and game | `CodeVeinDelivery`, `Code Vein` |
| Client under test | team 0, slot 1, name `Vein`, blank password |
| Scripted sender | team 0, slot 2, name `Script` |

1.  Connect the client under test to `Vein`. For #18, map item `590001` to a stackable
    consumable, and make own-world location `591001` available with reward `590002`.
2.  Send the first check with
    `task ap-test-rig AP_PYTHON=local/ap-test-rig/venv/bin/python -- check 591002 --port <port>`.
    Wait for the first delivery, then repeat with `591003`. Each invocation waits for its
    check acknowledgement. The first two wire indices should be 0 and 1 for the same item ID.
3.  Pick up `591001` on `Vein`. Its own-world confirmation should appear at wire index 2.
    Exercise the library's Found path or report `OwnItem::kAlreadyGiven` if the game gave the
    mapped reward. Compare game grant counts separately from wire receipt indices.
4.  Disconnect and reconnect `Vein` to the same running room. In `server.log`, compare each
    live `ReceivedItems.index` plus its item offset with the same positions in the reconnect
    packet (start index 0). The entries should match exactly. For the game-side checks, spend
    one stackable item before reconnecting, then compare the inventory and binding. Reload a
    save made after the first delivery to check that only effects missing in that save return.
5.  Stop `serve` with Ctrl-C. Start a fresh `serve` for replay and use a fresh disposable game
    save and isolated check-log/cache directories. The seed name is fixed, so reusing the prior
    run's check log would submit its old checks to the fresh room.

### Extended rooms

For development only, `serve --fixture manual` and `serve --fixture auto` (and `smoke` with the
same option) start the same seed with five more Script checks:

| Location | Item | Stand-in in the mod's rig catalog |
|---|---|---|
| 591004, 591005 | 590003 | Regen Activation Factor |
| 591006 | 590004 | Regen Extension Factor |
| 591007, 591008 | 590005 | three Needles of Unity, a stack the game limits |

`manual` sets Vein's slot data `auto_use_regen_factors` to 0 and `auto` to 1; the default
`canonical` room is #19's, unchanged, with no slot data. Send the extra checks with `check`
like the first two. Use a fresh disposable character per room: both rooms share the seed name.
The rig catalog lives in `src/ap/include/ap/rig.h` and applies only with `checks=delivery-rig`.

See [the wire evidence and limits](../research/ap-test-rig.md).

### Generated rooms

`tools/ap_generated_room.py` (`task ap-generated-room`) uses the same checkout and interpreter with
a packaged apworld, given as `--apworld`. It plays two players, Vein and Script, both Code Vein.
The rooms #79, #108, #113 and #125's Seal rehearsal use are fixtures of the five-check preview
catalog: they need the preview package, `python3 -E -s apworld/package.py --preview`, which
writes `build/preview/codevein.apworld`. The `v3` rooms below need the default package, with
data version 3. Each command reads `codevein/world.json` from the package and refuses the other
version before it generates anything:

```sh
task ap-generated-room AP_PYTHON=local/ap-test-rig/venv/bin/python -- generate --room a --apworld build/preview/codevein.apworld
task ap-generated-room AP_PYTHON=local/ap-test-rig/venv/bin/python -- serve --room a --apworld build/preview/codevein.apworld --port 38281
```

`generate` copies the apworld into the checkout's `custom_worlds`, writes both player files and
runs the pinned generator with the room's `--seed` (room `a`: defaults; room `b`: Vein's
`extra_pickups`; rooms `c` and `d`, for #113, defaults with Vein's first chest giving Awake MJ018
to Vein and to Script; each Code Vein slot has the template's `partner: none`, which changes no
placement). It prints the seed name, every placement and whether the room still fits #79's
scenarios: two identical receipts for Vein from Script, Add4 sending Script an item, and checks
`!collect` can take from Vein. The same seed gives the same room, under
`local/ap-test-rig/generated-*/`. `serve` does the same, then runs MultiServer on loopback with
`!collect` allowed and `!release` off. Against a running room, `check <location>` sends one of
Script's checks, `collect` has Script say `!collect` and prints the server's answer, and `status
Vein|Script` prints a slot's checked and missing locations, slot data and receipts by index.

The mod needs no `checks=` line for these rooms: a character binds to a room whose slot data it
reads (data/README.md), and then gets the catalog's articles and reports Add4, UC4 and, in room
`b`, the locker Coin. See [the
runs](../research/ap-test-rig.md#generated-rooms).

#### Reward swaps (#108)

Use a fresh room and a separate disposable save for each run. Use the generated-room setup
above, with `slot=Vein` and no `checks=` line. Select Offline at the game title. Substitute
`swaps` or `foreign` for `a` in the commands above. Both `generate` and `serve` check all four
placements and recipients against [the expected rewards](../research/ap-test-rig.md#reward-swaps-108)
before reporting success. A mismatch stops `serve` before it starts MultiServer.

*   `swaps` (seed 108009) uses Archipelago's `local_items` for both slots. The normal pool and
    access rules apply. Verify each award as it happens. The final inventory alone could also
    match the original game.
*   `foreign` (seed 123002) puts Script in ChecksFinder. Use the first chest for this run.
    Read Script's receipts with the command below. The rig's `check` and `collect` commands
    expect a Code Vein slot and do not apply to this room.

```sh
task ap-generated-room AP_PYTHON=local/ap-test-rig/venv/bin/python -- status Script --game ChecksFinder
```

#### Seal rehearsal (#125)

`seal` (seed 125004) is [the rehearsal's room](../research/ap-test-rig.md#underground-rehearsal-125):
Vein has `extra_pickups` and `oliver_seal`, Script the template's options. `generate` and `serve`
check both slots' placements before reporting success, so Vein's Seal is in Script's world and no
Vein check gives its own vanilla award. For a player run, `serve --room seal`, then Script's
`check 611001` while Vein is disconnected and `check 611002` while Vein waits outside Oliver's
arena; compare `status Vein` and `status Script` at the end. `rehearse` plays the same route with
a scripted Vein in a fresh room, then compares both slots' final checks and receipts and the single
`Goal` with the route's and stops; it exits 1 on any difference:

```sh
task ap-generated-room AP_PYTHON=local/ap-test-rig/venv/bin/python -- rehearse --apworld build/preview/codevein.apworld
```

#### Data version 3 rooms (#124, #125)

Four rooms cover #124's catalog in each option state. Both slots get the room's options:

| Room | Seed | `extra_pickups` | `oliver_seal` | Checks per slot |
|---|---|---|---|---|
| `v3` | 124101 | false | false | 33 |
| `v3-coin` | 124102 | true | false | 34 |
| `v3-seal` | 124103 | false | true | 33 |
| `v3-seal-coin` | 124104 | true | true | 34 |

`generate` and `serve` accept these rooms and check each slot's checks, its slot data
(`data_version` 3 and both features) and exactly one Seal for it when `oliver_seal` is on. The
Seal must not be behind its own slot's gate. `underground` generates each room, or only the rooms
given with `--room`, and serves it on a fresh loopback MultiServer. The scripted players then
check every location in a fixed order: the two slots alternate, and each takes its lowest
unchecked location. With the Seal on, a slot's gated checks (Oliver 611003 and the exit-side
pickups 611026 and 611028) wait until its own Seal is in its receipts from the server. A route
where neither slot can move fails as stalled. Both players reconnect when Vein is halfway, and
the room must keep their checks. Each receipt is compared with the generated placement for the
check just sent, at the next index of the server's whole list. After the route, each slot's
`ClientStatus` must be below Goal until that slot sends its own `StatusUpdate`. A cold Continue
replay of Vein's log and goal must change nothing. The final checks and receipts of each slot,
from index 0, must match the placements in check order. A difference exits 1, and the server
stops either way:

```sh
task ap-generated-room AP_PYTHON=local/ap-test-rig/venv/bin/python -- underground --apworld build/apworld/codevein.apworld
```

The run folders stay under `local/ap-test-rig/generated-*/`, which git ignores. They hold the
spoiler, the room and the server transcript.

## Frida scripts

`frida/` holds [Frida](https://frida.re) scripts that run in the live game: quicker than a mod
build for finding out what the game calls and when, and for driving it to a state to test in.
Frida is optional and only needed on the PC with the game (`pip install frida-tools`; written
against Frida 17). Nothing in the mod depends on it.

| Script | `PARAMS` | Does |
|---|---|---|
| `boot.js` | `{}` | from the logo screen to the most recent save, Offline, with no input (`research/engine.md`, "Boot path"); attach as soon as the game starts. Choose the save by restoring a save set first |
| `trace.js` | `{"match": "<regex>", "skip": "<regex>", "repeat": <ms>, "baseline": <ms>}` | prints `ProcessEvent` calls (`Class:Function on object`), a function on an object at most once per `repeat` ms (default 2000); calls seen in the first `baseline` ms (default 3000) are left out, so what is printed is what an action caused |
| `inspect.js` | `{"function": "Class:Func"}`, `{"class": "<name>"}`, `{"object": "<path or name>", "props": true}`, `{"enum": "<text>"}`, `{"names": "<text>"}` | a function's parameters and layout (`"raw": true` for its bytes), a class's instances and functions, an object's properties, the enums or functions whose names contain the text |
| `title_tick.js` | `{"owner": "<regex>", "perFrame": "<regex>", "rehook": <ms>}` | records only: per-thread `ProcessEvent` calls on objects whose class matches `owner` (default `Title`), a backtrace and the dispatching vtable slot of their first per-frame call, and the calls a second, threads and time of the engine's Tick and that slot's body, which it unhooks for 5 s after `rehook` ms (`research/engine.md`, "Game thread at the cold title"); attach at the title screen without a mod build that hooks either |

`frida/ue.js` is the engine helper every bundle starts with: it finds the engine by the mod's own
signatures (`src/build/internal/build/signatures.inc`), reads names, objects, properties and enums,
and calls `UFunction`s through `ProcessEvent`. The helper requires the function owner to be
the receiver's class or a base class. Check object lifetime and parameter types and sizes
separately. Qualify methods by owner even when packing arguments manually.

Two rules for a script:

*   **All of a script's JavaScript runs on one thread.** A `ProcessEvent` hook runs on the game
    thread and waits for that thread, so a long loop elsewhere in the script stalls the game. Call
    game functions from `ue.onTick` (inside the hook, on the game thread), never from a timer.
*   **Don't trace while reloading a mod build that hooks `ProcessEvent`**: the two hooks on one
    function are not coordinated. Detach Frida first.

Offline only, as for the mod (README): `boot.js` chooses Offline itself.

## The census

`task census-extract` then `task census` (issue #72, `research/locations.md`). The extractor needs
the [.NET 10 SDK](https://dotnet.microsoft.com/download) (the Nix dev shell has it; on Windows
`winget install Microsoft.DotNet.SDK.10`): CUE4Parse, the decided reader of levels and data
tables (docs/scope.md, "Reusing the co-op mod's work"), is a .NET library, so this one tool is C#.
Its NuGet packages are pinned in `census/packages.lock.json` (AGENTS.md, "Decisions"), which
`task census-build` checks (locked mode: a package or a lock that changed fails the build). To
move a package, change its exact version (`[x]`) in `census/Census.csproj` and run `dotnet restore
tools/census`, which rewrites the lock; Renovate's NuGet manager does the same. Checked on
Steam 1.53.93354: 214,803 files, 797 maps, no failure, about 4 minutes.

`census.py` also reads the community's lists, which stay under `local/census/community/` like
everything made from the game: the Archipelago Manual's `locations.json` (from its apworld,
`data/`) and a guide's TSV, `fextralife.tsv`, one line per area and item: area, item, separate
pickups, `ground` or `chest` (`#` starts a comment). Where they come from:
`research/prior-art.md`.

## The story audit

Run `task story-audit GAME_DIR="<install or copy>"` (defaults to `local/game/`). The input is
the folder above `CodeVein/Content/Paks`. The tool reads stock paks in place, with patches taking
precedence. It scans every effective `.uasset` and `.umap` header and walks the Kismet UFunctions
in packages whose name table mentions an audited callee. Checked on Steam 1.53.93354. The pak and
Kismet readers are adapted from [codevein-coop at 9375e9d][story-upstream] under its
[MIT license](story-audit/LICENSE).

The command prints coverage totals and replaces `local/story-audit/report.json` with a JSON
report. It contains the pak order, coverage counts, counts by callee and an `assets` map keyed by
full cooked package path. This map contains candidates and failed package reads. Each call gives
its owning function and 1-based export index, callee, zero-based serialized `package_byte`
(in the logical header-plus-export stream), and arguments in bytecode order. Arguments carry
the reflected parameter name when the owner and arity match. A literal `Symbol` is a quoted string
in `expression`. For a variable, property or computed argument, `resolution: "expression"`
preserves the operand text for follow-up. Resolve those values with their caller or authored
properties. `EvaluateExpression` strings can themselves be expressions.

`gaps` gives package or function failures, and `unconfirmed` gives raw call-shaped offsets that
could not be confirmed by the bytecode walk. A raw hit alone can be coincidental. The command
returns 1 for a fatal input error or if it writes a report with extraction gaps. Calls found
before a decode error stay in the report. The report covers the listed Blueprint callees.
Native routines, data-only gates and the runtime effects of branches or wrappers require other
evidence. See [the static findings](../research/story-order.md).

[story-upstream]: https://github.com/eight8pac/codevein-coop/tree/9375e9d/tools

## Requirements

The Python tools need Python 3.11 or newer. The Nix dev shell has it. On Windows, use the
[python.org](https://www.python.org/downloads/windows/) installer or
`winget install Python.Python.3.13`. The Archipelago rig has its own dependencies and Python
setup (above). The census extractor needs .NET.

## Rules for a tool

*   **Paths are arguments.** Nothing about one machine: no install folders, user names or drive
    letters in the code. A default may point inside this repository (`local/`), found from the
    script's own location.
*   **Game files are only read.** Open them read-only, never write next to them. Output goes under
    `local/` (gitignored), or to stdout; never commit what a tool extracts from the game
    (README, "Repository rules"). Save restoration writes into the given save folder after
    keeping a copy of what it replaces. The shared-data generator works from the reviewed
    catalog and writes build or packaging artifacts to its output directory.
*   **Plain Python on every platform.** The standard library only, unless a dependency is truly
    needed (then say so here and in the tool's help). Use `pathlib`, open text with an explicit
    `encoding`, and don't shell out to Unix tools: it must run on Windows without Nix.
*   **Run without the environment** (`python -E -s`): no `PYTHON*` variables and no user
    site-packages, so a tool runs the same on every machine. Python puts the script's own folder
    on the import path, never the current one, so a tool imports another by name, as
    `sigscan.py` imports `game_files.py`.
*   **A task for each tool** in `Taskfile.yaml` (run from the caller's folder, so relative paths
    work), listed in the table above.
*   **Help and errors.** `argparse` with a one-line description; exit with a message, not a
    traceback, for a wrong path or input. Tools that read files the game's build
    determines say which build they were checked on (`research/README.md`).
*   **Tested** where it can be without the game: a `test_<tool>.py` beside it (`unittest`, on
    made-up files), run by `task test` and CI on Linux and Windows.
*   **In Google's Python style** ([docs/standards/style.md](../docs/standards/style.md)):
    formatted with `task fmt` (ruff, `ruff.toml`) and linted with Google's pylintrc
    (`task lint-python`, `.pylintrc`).
