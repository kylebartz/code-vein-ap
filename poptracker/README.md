# Code Vein Underground tracker

Install [PopTracker 0.36.0 or newer](https://github.com/black-sliver/PopTracker/releases).
Copy a release's `code-vein-poptracker-<version>.zip` into its `packs` directory or drop the ZIP
onto the PopTracker window. Open **Load**, select **Code Vein - Underground**, then
**Checks Only**. The ZIP stays intact. The pack has no map: of the Underground's 34 checks only
five have a calibrated marker (#124), so **Underground Map** is built only for the five-check
test fixture with a map bundle (below), and a release's pack never has it until the drawn map's
redistribution is verified.

*   **Underground Map** shows the area as the game's map screen draws it, with a marker per
    active check, the Mistles, doors and ladders. Point at a marker to see its check. A grey
    marker is cleared; any other shows its reachability by colour: green reachable in the
    seed's logic, red blocked, blue unknown. The settings button in the toolbar opens
    **Extra pickups**, **Oliver Seal**, the Seal's counter and, if the room's data can't be
    read, "Can't read room settings. Check tracker and world versions."
*   **Checks Only** lists each active check as a row. A cleared row shows DONE with a grey
    checkmark. Any other row shows its reachability with a word, a shape and a colour: OPEN
    with a green circle, LOCKED with a red crossed square, UNKNOWN with a blue diamond. The
    status line counts cleared checks against active ones, then the rest by state.
*   Completion is tracked apart from reachability: clearing a check never changes whether it
    is reachable. The pack knows no out-of-logic routes, so it never shows yellow (sequence
    break). Inactive checks are hidden: the locker check appears only with **Extra pickups**.
    A check excluded from progression placement stays visible while it is active.
*   For manual tracking, set **Extra pickups** and **Oliver Seal** to match the seed's options,
    and count **Seal: Oliver Collins** once you have it. Left-click a check, its row or its map
    popup's, to mark it cleared, and right-click it to undo.
*   For direct tracking, click **AP** and enter the room address, slot name and optional
    password. Each connection replaces the checked state and the setting with the room's
    snapshot; clicks don't change it. The tracker keeps the last room snapshot when
    disconnected. To start over manually, disconnect, reload the pack with **Ctrl+F5**, and
    clear the saved state with **F5** if needed.
*   The pack shows no rewards: no item tally, location contents or placement data. It only
    counts receipts of items that a check's rule requires, each receipt index once: only
    Seal: Oliver Collins. With **Oliver Seal** on, Oliver is LOCKED until it arrives; with it
    off, the Seal plays no part. Whether Oliver's own check is cleared doesn't change that.
*   Incompatible slot data means the seed's availability is unknown. Every potential check
    shows unknown until a compatible room connects. A room that doesn't list an active check
    also leaves that check unknown.

## Build and verify

The map comes from the game's own map meshes, drawn by a maintainer who has the game into a
map bundle. Packaging needs only the bundle, not the game. From the repository root with
Python 3.11+ and Lua on `PATH`:

```sh
task census-extract GAME_DIR=<install>   # once per game build: local/census/
task radar-map                            # the bundle, in local/poptracker-maps/
python poptracker/package.py --preview \
  --maps local/poptracker-maps/code-vein-poptracker-maps-underground-2.zip
python poptracker/tests/test_pack.py
```

`task radar-map` names the build from `local/game/VERSION` (`task game-copy`), or from
`-- --build "<build>"`; `-- --preview` also writes the image. The bundle's name carries the
configuration's version (`poptracker/maps/underground.toml`). It holds the image, the
markers and the SHA-256 of each file; the bundle and the image stay in `local/`, never in Git.

A release's ZIP is built with `--public` (by `task package`, README, "Releases"): Checks Only
alone, without the map variant, its route, the placeholder image or a bundle's map, with
`--version` as the manifest's `package_version` and its members sorted and dated `--mtime`, so the
same sources give the same bytes. A ZIP with the map for anyone else must be built with
`--maps`. Packaging then checks the bundle (its format, files, checksums, image size and a marker
for every check) and stops with exit 1 and no archive if it is missing or doesn't match, or if a
check has no calibrated marker in `landmarks.json`: today that admits only the five-check
`--preview` fixture. Without a calibrated marker for every check the ZIP is Checks Only alone,
as with `--public`, and the 29 uncalibrated rows are named after their catalog location. Without
`--maps` the ZIP keeps the pack's own placeholder artwork, for tests and development only. The
ZIP's `maps.json` names the bundle's version, checksum and source build. The drawn map's
redistribution is the project's planning assumption, not a verified permission ([research](../research/poptracker.md#map-129)).

`--output` selects an archive path. `--projection` packages a given `tracker.json` instead;
the tests use it for synthetic item gates. Packaging regenerates the [shared tracker
projection](../data/README.md) in a temporary directory and packages it with runtime mappings
derived from it.

For a clean-install smoke test, copy the built ZIP into a fresh PopTracker profile and open each
variant. Test mouse input offline and connect to a real Archipelago room or use the local
protocol fixture below. Its rooms are the five-check preview's (data version 2): use them with
a `--preview` pack; the default pack shows every check unknown for them. The fixture requires
Python's `websockets` package.

```sh
python poptracker/tests/room.py sequence 38278
poptracker --load-pack code-vein-underground --pack-variant map \
  --ap-host ws://127.0.0.1:38278 --ap-slot Tracker
```

The `sequence` room serves successive connections of the same tracker. It closes each one,
and PopTracker reconnects on its own. First comes the default seed: Add4 DONE, three rows OPEN,
the locker hidden, then First chest DONE after four seconds. The same seed again leaves the
same state. The extra seed shows UC4 DONE, four OPEN rows with the locker, and Extra pickups
on. An incompatible room shows the error and five UNKNOWN rows. The extra seed again
restores its state. On the map the rows are the markers' colours. `default`, `reconnect`,
`extra` and `incompatible` serve one of those rooms to every connection. Repeat with
`--pack-variant checks`.
