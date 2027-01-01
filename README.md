# Code Vein Archipelago

[![CI](https://github.com/kylebartz/code-vein-ap/actions/workflows/ci.yml/badge.svg)](https://github.com/kylebartz/code-vein-ap/actions/workflows/ci.yml)

An [Archipelago](https://archipelago.gg) multiworld randomizer for
[Code Vein](https://store.steampowered.com/app/678960/CODE_VEIN/) (PC, Steam).

**Status:** research. Nothing playable yet.

Three components are available to build from source and will share one release.

*   The **client mod** (`src/`) observes checks and can grant items in development builds.
    It will connect to Archipelago and deliver items in game.
*   The [**apworld**](apworld/README.md) generates Underground preview multiworlds with
    Code Vein locations, items and an Oliver Collins test goal.
*   The optional [**PopTracker pack**](poptracker/README.md) shows which Underground checks
    are cleared and reachable. It supports manual tracking and direct Archipelago tracking.

Code Vein runs on a modified Unreal Engine 4.18, so engine internals (GObjects, FName,
ProcessEvent) are located with our own signatures rather than off-the-shelf UE tooling.
Findings live in [`research/`](research/); what the randomizer will do, and in what order, is in
[`docs/scope.md`](docs/scope.md).

## Development

### Requirements

*   **Linux or macOS**: [Nix](https://nixos.org/download) with flakes. `nix develop` (or
    [direnv](https://direnv.net/), via `.envrc`) gives a shell with everything: clang-cl, lld-link,
    CMake, Ninja, [Task](https://taskfile.dev), Python, and Microsoft's CRT and Windows SDK. The SDK
    is downloaded under the
    [Microsoft Visual Studio license](https://visualstudio.microsoft.com/license-terms/mt644918/),
    which using the shell accepts (see `flake.nix`). Without Nix,
    `xwin --accept-license splat --preserve-ms-arch-notation` makes the same SDK layout; point
    `WINSDK_DIR` at its output.
*   **Windows**: Visual Studio 2022 with the C++ workload (it includes CMake and Ninja), and
    [Task](https://taskfile.dev/installation/) (`winget install Task.Task`). Run commands from a
    Visual Studio developer prompt. Every build and the tools need Python 3.11 or newer
    (`winget install Python.Python.3.13`): CMake runs the shared-data generator at configure
    time for the mod's catalog header and its test.
*   **To run the mod**: Code Vein on Steam, version 1.53.93354, on Windows.

### Commands

`task` lists them; each wraps CMake, so the CMake presets work just as well without Task.

| Command | Does |
|---|---|
| `task build` | development build (preset `cross`, or `msvc` on Windows; override with `PRESET=`) |
| `task release` | release build: the mod alone, without the hot-reload host and its command port (`VERSION=` sets the version it reports) |
| `task package VERSION=<version>` | the release's three downloads (mod ZIP, `codevein.apworld`, PopTracker ZIP) with `SHA256SUMS`, `provenance.json` and `NOTES.md` in `build/<preset>-release/dist/`, then `task release-check` on them (below, "Releases") |
| `task release-candidate VERSION=<version>` | the winmm.dll release candidate (#139, not a release): its mod ZIP in `build/<preset>-release-winmm/dist/`, checked by `tools/loader_check.py`, and the Windows smoke test in `build/<preset>-release-winmm/winmm-smoke/` ([research/release-loader.md](research/release-loader.md)) |
| `task release-check VERSION=<version> COMMIT=<commit>` | the preflight on a staged set: the three downloads, their checksums, provenance and contents against the checkout (`tools/release.py`) |
| `task deploy GAME_DIR=<install folder>` | builds, then copies the stage into a Code Vein install |
| `task fmt` | formats C++ (clang-format), CMake (gersemi), Nix (alejandra), Python (ruff) and JavaScript (Prettier); needs Nix |
| `task verify` | the gate CI runs as is: format check and the linters (not on Windows), the strict and release builds, the tests, and `task sigscan` if the game exe is in `local/game/` (or `GAME_DIR=`). Run it before pushing |
| `task test` | runs the tests without the game: the tools', and the mod's unit tests with sanitizers (`native` and `native-tsan`; `msvc-test` on Windows; below, "Tests") |
| `task coverage` | the unit tests' line coverage of `src/` (`native-coverage`, gcovr), in `build/native-coverage/coverage.txt` |
| `task host -- menu-pointer` | development only. Sample the controller cursor and look flags and the field menu’s mouse settings and hover state once in a quiet Offline field. |
| `task host -- auto-stats 1` | development only, in a quiet Offline field. Keep the stock cursor visible while the top inventory owns input. Show the verified Archipelago status snapshot below the map when Stats opens at 3840×2160 and 2× UI scale. Use `auto-stats 0` to disable. Field exit and reload also disable it |
| `task host -- settings-control 1` | development only. After `auto-stats 1` with inventory closed, add a read-only Settings checkbox to the next Stats card. A click opens a dimmed view of the same snapshot. Use `settings-control 0` to disarm. If removal is pending, wait for `settings-pointer` to report absence before clicking through. No connection changes |
| `task host -- settings-actions 1` | Experimental development controls. After `auto-stats 1`, with inventory closed, enable **real** connection requests with the configured credentials. On an unbound character, review the offer before choosing Yes. On a bound character, Disconnect asks for confirmation. Reopen Stats to check the result after binding or a queued connection change. Save normally after binding before leaving the game. Use `settings-actions 0` to remove the control. The observers remain idle until unload. [Steam trial and limits](research/connection-ui.md#first-binding-on-steam) |
| `task host -- settings-pointer` | development only. Sample checkbox, dimmer and view state and report the control and dialog bounds in viewport pixels |
| `task game-test` | in the running game, with a save loaded: reloads the mod and runs its in-game suites (below, "Tests") |
| `task fmt-check`, `task lint`, `task source-checks` | the format check, the linters (`task lint-cpp`: clang-tidy on the `cross-strict` build and cpplint; `lint-python`: pylint; `lint-shell`: shellcheck; `lint-js`: ESLint; `lint-markdown`: markdownlint) and the source checks (game-mod-libs' marker check, `tools/source_checks.py`, `tools/shared_check.py`) on their own |
| `task generate`, `task structure` | writes the rules table in `AGENTS.md` and the checks table in `docs/standards/README.md` from `checks.yaml` and the pages; checks them, the pages, the registry, the review files' citations and the exceptions waiting on an issue (in `task verify`) |
| `task sigscan` | checks the mod's signatures against the exe in `local/game/` (or `GAME_DIR=`), without the game |
| `task host -- <command>` | sends a command to the running game's hot-reload host (or through it to the mod) and prints the reply |
| `task saves`, `task save-backup SAVE_SET=<name>`, `task save-restore SAVE_SET=<name>` | lists, makes and restores named save sets in `local/saves/` (below, "Test saves") |
| `task frida SCRIPT=boot` | on the PC with the game: from the title screen to the most recent save offline, no input; `trace` and `inspect` watch and read the engine ([`tools/README.md`](tools/README.md), "Frida scripts") |
| `task game-id GAME_DIR=<install folder>` | prints which build of the game an install is |
| `task game-copy GAME_DIR=<install folder>` | copies the exe and paks into `local/game/` for static work |

The `game-*` tasks run the scripts in [`tools/`](tools/README.md), which work on the game's files
(read-only) for research and data extraction.

The CMake presets: `cross` (Linux, macOS) and `msvc` (Windows) are development builds, where a
warning stays a warning; `cross-strict` and `msvc-strict` are the same with warnings (the compiler's
and CMake's) as errors; `cross-release` and `msvc-release` are strict release builds; `native`
(Linux, macOS) builds the layers' portable parts and their tests with the host's compiler under
AddressSanitizer and UndefinedBehaviorSanitizer, `native-tsan` the same under ThreadSanitizer,
`native-coverage` with coverage; `msvc-test` is the Windows one (MSVC, AddressSanitizer).
`cmake --workflow --preset <name>` configures and builds one. CMake files are formatted with gersemi
(`task fmt`).

CI (`.github/workflows/ci.yml`) runs `task verify` on every push to `main` and every pull
request: on Linux in the dev shell, and on Windows with MSVC, Python 3.11 and Task. It runs one
of verify's parts per job, so they run at once: `verify-checks` (the format check, the linters, the
markers and structure checks and `sigscan-if-present`, on the strict preset configured but not
built), `verify-build` (the strict build), `verify-package` (the release build and its zip) and
`verify-tests`; `task verify` runs the same four in that order. A check that runs in CI runs in
`task verify` too, and nothing else does; CI adds only the coverage report (`task coverage`) to the
Linux tests job's summary.
The Loader candidate workflow (`.github/workflows/loader-candidate.yml`) is separate and manual,
outside `task verify`: it builds the winmm.dll release candidate on Windows and runs its smoke test
([research/release-loader.md](research/release-loader.md#smoke-test)).

Builds are staged under `build/<preset>/stage/`, laid out like the game folder. `.clangd` points
clangd at the cross build's `compile_commands.json`.

The build fetches [game-mod-libs](https://github.com/kylebartz/game-mod-libs) (pinned in
`CMakeLists.txt` by a commit's archive and its hash). Its hot-reload library provides the contract
the mod exports, and the host that reloads it during development. Its Archipelago library is the
mod's client: connection, saves, items and checks, following the rules in its
[specification](https://github.com/kylebartz/game-mod-libs/blob/main/archipelago/SPEC.md). To work
on both at once, configure with
`-DFETCHCONTENT_SOURCE_DIR_GAME-MOD-LIBS=<your game-mod-libs checkout>`.

### Running a development build

The mod (`code-vein-ap.dll`) is loader-agnostic: it exports the hot-reload contract
(`gml_mod_init`, `gml_mod_shutdown`) and nothing else. During development it is loaded like this:

1.  [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases) (x64),
    installed once as `CodeVein/Binaries/Win64/winmm.dll`, loads `.asi` files from `scripts/`.
    (Its `xinput1_3.dll` build crashes this game: the game looks XInput functions up by ordinal.)
2.  `task deploy GAME_DIR=".../steamapps/common/CODE VEIN"` installs `scripts/hot-reload-host.asi`
    (the hot-reload host from game-mod-libs), `scripts/code-vein-ap.dll` and
    `scripts/THIRD-PARTY-NOTICES.txt`, and the Archipelago icon's pak in
    `CodeVein/Content/Paks/`, which the mod needs to start.
3.  Start the game. The host loads the mod, and reloads it whenever the file changes: deploy
    again for a DLL update. Restart the game after installing or changing the pak.
4.  The host logs to `scripts/hot-reload-host.log` (the mod's messages included) and takes
    commands on `127.0.0.1:27050`: one line per connection, answered until it closes. They are
    `status`, `reload`, `load`, `unload` and `log [lines]`: send one with `task host -- status`.
    Any other command goes to the mod's development commands, which `task host -- help` lists:
    `engine` finds and checks the engine's entry points again and replies with the build and their
    addresses; `classes` lists every class, `dump` every type with its fields (for `task sdk-diff`:
    `task host -- -o local/dump/types.txt dump`), `types` the game layer's declarations and what
    each resolved to (for `tools/sdk_diff.py --declared`), `player` names the player character and
    the deaths the hook on `AIDataManager:OnPlayerDeath` and the items the hook on
    `ItemComponent:RPCServer_GainItem` have seen since this load, `partner` the player's partner,
    its actor, whether the field is the Underground and the story symbols that set it
    ([research/story-order.md](research/story-order.md#partner)), `flags` what the
    flag journal saw (the hooks' writes and how they compared, its passes, the copy's size, whether
    the game is in the world), and `perf` replies with the frame times, the mod's tick work, each
    hook's cost and the walks of the object array since the last `perf`
    (docs/standards/performance.md). Those on the game thread work once the engine has ticked,
    which it does at the title screen (`research/engine.md`, "Game thread at the cold title").
    Release builds have no commands.
    The host only listens on localhost; from another machine, forward the port
    (`ssh -L 27050:127.0.0.1:27050 <game machine>`) or give `HOST_PORT=<host>:<port>`.

Load an Offline save before using the commands that change the game. Use a disposable test save
and back it up as described below. Writes can persist at the next autosave. Grants require a live
player in a settled field and refuse open menus, dialogs and cutscenes.

| Command (after `task host --`) | Action |
|---|---|
| `preview-send "Progressive Hookshot" "Alice Smith"` | Preview one `Alice Smith's Progressive Hookshot` ×1 with the Archipelago icon. Quote each name containing spaces. Maximum 256 UTF-8 bytes per input. |
| `preview-burst 8` or `preview-burst 12` | Alternate numbered Chemical Light notices and sample sends in the same stack. Includes a repeated send. |
| `preview-lengths` | Preview eight labels including wide, narrow, Unicode and long names. Allow the stack to drain before another test. |
| `preview-pickup-label` | In a quiet Offline field, submit one sample “Alice's Hookshot” ×1 with the Archipelago icon. No award or AP traffic. Never retry an uncertain submission. |
| `check-pickup-label` | In a quiet Offline field, set and check a temporary item’s name and Archipelago icon. No grant or notification. |
| `check-display-item` | In a quiet Offline field, create one temporary item and check its class and owner. No grant or notification. |
| `pickup-texture` | In a quiet Offline field, look up the Archipelago pickup texture (installed by `task deploy`) once and check its name, class, package and 512 × 512 size. Reports the lookup time, or that it was not found. No display, grant or write. |
| `preview-pickup <count>` | Submit one Chemical Light notice with count 1–8 to the field HUD without awarding anything. Acceptance alone does not establish that a row appeared. |
| `give <asset-path> <count>` | Grant the article at the full `CodeVein/Content/…` path from the `asset` column of `local/census/articles.tsv` (`task census`). Weapons and veils arrive at +0. Use count 1 for keys, maps, vestiges, Blood Codes and gifts. |
| `give-level <asset-path> <count> <level>` | Grant a weapon or Blood Veil at an explicit reinforcement level for testing. |
| `inventory <asset-path>` | Read current carried and stored counts, including equipped copies. An acquired Blood Code or gift counts as one. |
| `ensure-regen <asset-path> <level>` | Raise the corresponding Regeneration level to at least the requested level. |
| `give-haze <amount>` | Add Haze to the current balance. |
| `set-flag <symbol> <0-or-1>` | Write a boolean or story progress symbol through the game's save manager. |
| `reload-progress` | Ask the loaded scenario progress loaders to reapply the current story state. |
| `teleport <FieldID> <PointIndex>` | Request a spawn at the given checkpoint. The arguments are the game's zero-based checkpoint indices. |
| `kill` | Start the current player character's death sequence. |
| `session` | Read the game's network mode and session queries (rescue state, multiplay, other players) and their verdict; read only. |
| `session-refuse <0-or-1>` | Test only: 1 makes Archipelago's guards refuse a session that reads quiet, with a refusal named synthetic; it never lets an unsafe one through. 0 or a reload turns it off. |
| `settings-dummy-read` | Test only, takes no arguments: on one private, masked edit box that is never shown, sets a fixed dummy text, reads it back through the Settings draft reader, blanks it and checks it reads empty. Replies with one fixed line (matched, mismatched, unavailable, failed, or failed with cleanup incomplete) and never prints or logs text. No real draft is read or enabled. |
| `title-probe` | Test only, read only: arms a probe for up to 3600 engine ticks (about 60 s at 60 ticks a second, longer when frames are slow) or 8 visits at the title. For each visit to the Online/Offline choice it logs whether the menu was first seen opening (early), already open (late) or unreadably (unknown), and what the native `SetSelectable` would dispatch to. It changes nothing in the game. |
| `position` | Report the player character, its world, location and facing. |
| `nearest <radius>` | List up to 10 ground items and chests within the radius (cm): distance, placement key, location and state (untouched, taken, opening, opened, or state unavailable). Walks the object array once. |
| `goto <point>` | Move the player once to a verified approach point (`coin`, `heavy-axe-chest`, `oliver-outside`) beside its anchor in the loaded field. It needs a settled Offline field with no menu or cutscene. It refuses to move if the Coin's or chest's state can't be read, and fails with both readings if that state changed or became unreadable (no retry or move back). An opened chest can be revisited; a taken ground item's actor is gone, so its point then fails as not loaded (unavailable, not proof of collection). All three are verified. `oliver-outside` stands on the ramp outside Oliver's west wall, and also refuses unless his arena reads inactive, undefeated and before Phase 1, and fails if it reads differently after the move. |

For startup, `task frida SCRIPT=boot` selects Offline and invokes Continue. Detach Frida after
the save loads and before reloading the mod. See [the flag-write experiments](research/progress-flags.md)
for what changes when a flag is written.

Play offline (title screen) while testing. To uninstall, remove only the installed mod and loader
files from `Win64` and `CodeVeinAP-WindowsNoEditor.pak` from `CodeVein/Content/Paks/`.
The choice of loader for players is still open.

### Archipelago connection

Create `archipelago.cfg` in `%LOCALAPPDATA%\CodeVein\Saved\`, beside `SaveGames`. For the
[local delivery rig](tools/README.md#archipelago-delivery-rig), use a disposable character
and set the port to the rig's listening port. The example uses port 38281.

```ini
server=ws://127.0.0.1:38281
slot=Vein
checks=delivery-rig
```

Use UTF-8 without a BOM. Each setting takes one line, with optional spaces around `=`.
Blank lines and lines beginning with `#` are ignored. `password` is optional and defaults
to empty. Internal spaces, `#` and additional `=` characters in a value are literal.
Keep this local file private. The host log gives connection results without printing settings.

Choose Offline in Code Vein and create a character with the mod active. The first native save
stores its unbound Archipelago ID. The mod can attach as soon as it verifies that first save,
while the new character is still loaded. A later load verifies the stored ID again.
A character without an Archipelago record cannot connect.
A save from an older mod version can connect if its carrier and library binding formats are
supported. After upgrading the mod during play, load the character from the title to verify its
saved ID. The host log reports an unsupported format so the player can choose a compatible
build or save.

The mod reads the config file at startup and on reload. It attaches and stores eligible character
bindings even without a config file. First binding requires explicit consent after the first
verified save. Only the development build has controls for this trial. They use the
configured server, slot and password. There are no text fields.

1.  In a quiet Offline field with the inventory closed, enable `auto-stats 1` and then
    `settings-actions 1` with `task host --`.
2.  Open Stats, then Settings on the unbound character. Choose **Connect**.
3.  Check the full seed, slot name and number of checks to merge. Choose **No** to stay
    unbound. To retry, reopen Settings. Choose **Yes** only for the intended room.
4.  After confirmation, save the character normally to persist the binding. The server
    can receive merged checks before that save.

These controls still need Steam testing. A bound character uses its saved slot name and
requires the same seed.
Returning to the title disconnects the client. The library retries a dropped connection while
the character is loaded. If the host log reports a failed binding, reload the character to retry
the queued offline checks. If the unbound check log cannot be read, restore access to it and
hot-reload the mod before exiting. Check that the pickup appears in the log. Exiting the game
discards pickup evidence that is still held only in memory.

The optional `checks=delivery-rig` setting enables one stand-in check for the Add4 Awake
MJ018 pickup in Ruined City Underground. An unbound character with this check must bind to
Vein in the #19 fixture, even if the setting is later removed. Its library check log is in
`SaveGames\archipelago`, and sends the check once the character connects to its slot.

Without `checks=`, a character binds only to a room generated from the apworld whose slot data
this build reads: the versions, goal and settings in [data/README.md](data/README.md).
The Underground catalog has 33 checks plus the optional Coin. The expanded set still
needs in-game verification. A room whose slot data
doesn't match gives nothing and the mod stays offline. A rig character never binds to a generated
room, or a generated one to the rig. [Generated rooms](tools/README.md#generated-rooms) can be made
locally for testing.

### Hangs and crashes

Development builds watch for both and say so in the host's log:

*   **A hang:** if the game thread doesn't tick for 15 s, the mod logs its stack (`watchdog: the
    game thread … hasn't ticked`) and writes a minidump to `scripts/code-vein-ap-dumps/`. It logs
    again when the game ticks again, so a long load shows up as a stall that ended.
*   **A crash:** the mod logs any access violation (or similar fault) with the thread and its
    stack (`exception 0xC0000005 …`). These are first-chance: one the game handles itself is
    logged too. If nothing handles it, the game's own crash handler writes `UE4Minidump.dmp` and
    `CodeVein.log` to a new folder in `%LOCALAPPDATA%\CodeVein\Saved\Crashes\`, and the game log's
    `LogWindows: Error` lines have the callstack. The game's CrashReportClient window then offers
    to send a report: close it without sending.

Stack lines read `module+offset`. The game exe has no symbols and loads at `0x140000000`, so an
exe frame is an address to look up in Ghidra. Open a dump in WinDbg (or
`cdb -z <file>`). Point it at `scripts/` for the mod's PDB (`.sympath+ <scripts folder>`), then
use `.ecxr; k` for a crash, or `~~[<thread id>]s; k` for the game thread of a hang (the log
gives its id). `task host -- hang <seconds>` and `task host -- crash` cause one of each on the
game thread, to check that this works.

### Tests

Two tiers ([docs/standards/testing.md](docs/standards/testing.md)):

*   **Unit tests** (`tests/`, doctest), without the game: each layer's portable code against fake
    memory and a fake engine laid out as in [research/engine.md](research/engine.md) (names, the
    object array, classes, properties, functions and calls), the entry boundary, the signature
    scanner, the game-thread queue (threads, timeouts, stopping) and the command registry.
    `task test` runs them under the sanitizers, `task coverage` measures them; CI runs both.
*   **In-game suites** (`src/dev/game_tests.cc`, development builds): what only the live game can
    show, against the engine itself: the build and its signatures, the engine's entry points, names,
    classes and their layout, a function's flags and address, a call through `ProcessEvent`, the
    game thread's tick, and all of it again after a hot reload. With a save loaded,
    `task host -- test` runs them and replies `pass`, `fail` or `skip` per suite; `task game-test`
    reloads the mod first, then checks every suite in `tests/game/suites.txt` passed. Run it after
    a change to the engine, build or game-thread code, before pushing; nothing in CI can.

### Test saves

Saves are in `%LOCALAPPDATA%\CodeVein\Saved\SaveGames\` (under Proton:
`<Steam library>/steamapps/compatdata/678960/pfx/drive_c/users/steamuser/AppData/Local/CodeVein/Saved/SaveGames`).
Back them up before testing anything that writes to one. Tests start from saves at known points,
kept as named **save sets** in `local/saves/` (never in git). A set is a copy of the whole
`SaveGames` folder, the mod's `archipelago` folder included, with a note:

```sh
task saves                                                # list the sets and their notes
task save-backup SAVE_SET=new-game NOTE="after character creation"
task save-restore SAVE_SET=new-game                       # with the game closed
task save-restore SAVE_SET=_previous                      # undo the last restore
```

Off Windows, add `SAVE_DIR=<the SaveGames folder>`. Close the game before restoring: it keeps the
loaded save in memory and writes it back. A restore replaces everything in `SaveGames`, keeping
what was there as the set `_previous`.

**Turn off Steam Cloud for Code Vein on the PC you test on** (Properties, General, "Keep game's
saves in the Steam Cloud"). With it on, Steam puts the cloud's saves back when the game starts, so a
restored set doesn't stay restored. With it off, the cloud copy is left as it was.

Continue loads the most recent save, so with a set holding one save, `task frida SCRIPT=boot`
(on the PC with the game, Offline; `tools/README.md`) goes from launch into that save with no
input.

The standard sets, which tests and research refer to by name; make your own from the
description. A new one is added here with the change that first needs it.

| Set | Story point | Used for |
|---|---|---|
| `empty` | no saves at all (empty `SaveGames`, start the game once, quit at the title screen). The game asks to accept the terms of use again, since that is kept in `CommonData` | the very first start |
| `new-game` | one save, slot 0: the game's own first save after character creation, at the start of the prologue before moving. Made from a `CommonData` that had accepted the terms and no `GameData` files: Offline, New, any name, default appearance, Confirm; the game saves as the prologue starts; quit there | starting from scratch; the first pickups and Mistle; binding a fresh save |

Story-stage sets come with the story-order study (R1). They are named after the story symbol
the save has just reached, lower-case (`reached_st05`, `boss_st02`; [docs/scope.md](docs/scope.md)),
with `before-` for a save at the Mistle in front of that point (`before-boss_st02`).

Working on the game itself (signatures, static analysis, exploration tools): see
[research/README.md](research/README.md#studying-the-game).

## Releases

Each release has three downloads built from one commit, with `SHA256SUMS`, `provenance.json`
(version, commit, its time, each download's SHA-256) and the notes:

| Download | For | Install |
|---|---|---|
| `code-vein-ap-<version>.zip` | players | unzip into the Code Vein folder: it holds `CodeVein/Binaries/Win64/scripts/code-vein-ap.dll` and `THIRD-PARTY-NOTICES.txt` beside it, and `CodeVein/Content/Paks/CodeVeinAP-WindowsNoEditor.pak`, which the mod needs to start. Until the loader is chosen ([scope.md](docs/scope.md#decide)) it needs a loader that provides the hot-reload contract (for now, the development setup above) |
| `codevein.apworld` | seed generators | Archipelago's `custom_worlds` folder ([setup guide](apworld/codevein/docs/setup_en.md)) |
| `code-vein-poptracker-<version>.zip` | tracker users | PopTracker's `packs` folder, not unpacked ([pack](poptracker/README.md)); Checks Only, with no map |

Every release is a **preview**, a GitHub pre-release, until a seed is playable: there is nothing to
play yet. The notes list what each download was made for and tested with.

The Release workflow (`.github/workflows/release.yml`) builds them in the Nix dev shell (`task
package`) and publishes them:

*   a **version tag** makes a GitHub release of that version, once: `v0.1.0-preview.1` now,
    `git tag v0.1.0-preview.1 && git push origin v0.1.0-preview.1`. A tag that already has a
    release fails before uploading;
*   every **push to `main`** (or a run started by hand on `main`) replaces the `dev` pre-release
    with a build of that commit (`dev-<commit>`), only while that commit is still `main`'s tip.

Before uploading anything it runs the preflight (`task release-check`, `tools/release.py check`) and,
while the repository is public (GitHub attests only public repositories' builds), makes and checks
each download's and the DLL's build provenance attestation. It uploads to a draft of its own,
downloads that and runs the preflight again, and only then publishes. A failure before publishing
keeps the old `dev` and removes the draft. Publishing `dev` isn't atomic: the old release and its tag
are deleted, then the draft takes the tag. A stop between the two leaves no `dev` but the verified
draft, which the workflow's Publish step says how to publish. A rolling `dev` needs GitHub's release
immutability off; the workflow fails before deleting anything if `dev` is immutable.

The preflight fails on a missing, extra, damaged or mismatched file: each ZIP's members must be
sorted and dated the commit's time; the DLL must report the version and hold no development command;
the apworld must hold exactly the checkout's `apworld/codevein`, the generated `world.json` and Build
APWorlds' manifest; the pack must be Checks Only alone, with the checkout's whole tracker projection
and its own files, no map; `SHA256SUMS`, `provenance.json` and the notes must match.

**The v1 path.** Releases are tagged `v<major>.<minor>.<patch>-preview.<n>` while they are
previews. Once a seed is playable (M5, [scope.md](docs/scope.md#milestones)), the change that
makes it so removes the workflow's `-F prerelease=true` (Upload to a draft) and the preview line
of the notes (`NOTES` in `tools/release.py`); `v1.0.0` is then the
v1 milestone's release.

**Checking a release.** `sha256sum -c SHA256SUMS --ignore-missing` checks the downloads, and
`gh attestation verify <download> --repo kylebartz/code-vein-ap` checks each one's build provenance
attestation: that the Release workflow built it from the tag. Builds are reproducible, so anyone can
rebuild a tag and compare:

```sh
git checkout v0.1.0-preview.1
nix develop -c task package VERSION=0.1.0-preview.1   # the version without the v
cat build/cross-release/dist/SHA256SUMS               # the DLL's, the apworld's and the pack's lines match
```

The same commit and version give the same files in any folder, on any machine with Nix (the dev
shell pins the compiler and the Windows SDK in `flake.lock`; the apworld and the pack are written
with sorted members dated the commit's time). `task package` fails if the DLL holds a name from an
anonymous namespace, which would carry a hash of the build folder. An MSVC build differs: compare
cross builds only. Compare the DLL rather than the mod's ZIP, which records who owned the files
when it was made.

## Contributing

Work is tracked as [GitHub issues](https://github.com/kylebartz/code-vein-ap/issues) grouped by
milestone. [docs/tracking.md](docs/tracking.md) describes the conventions: issue labels and
dependencies, how findings and progress are recorded. The plan is [docs/scope.md](docs/scope.md),
progress is [docs/coverage.md](docs/coverage.md), and what is known about the game is the
research map in [research/README.md](research/README.md).

## Repository rules

*   Never commit game files or anything generated from them (binaries, SDK dumps, databases).
    Use the ignored `local/` directory for those.
*   Findings (names, signatures, offsets, notes) are text and belong in `research/`.
*   Nothing about one developer's setup: no machine names, local paths or personal tooling. Builds
    work with plain CMake on Windows.
*   Code standards for the mod: [docs/standards/](docs/standards/README.md); its structure:
    [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## License

MIT, see [LICENSE](LICENSE).
