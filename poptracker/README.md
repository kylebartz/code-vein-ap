# Code Vein Underground tracker

Install [PopTracker 0.36.0 or newer](https://github.com/black-sliver/PopTracker/releases).
Copy `code-vein-poptracker-0.1.0.zip` into its `packs` directory or drop the ZIP onto the
PopTracker window. Open **Load**, select **Code Vein - Underground**, then choose
**Underground Map** or **Checks Only**. The ZIP stays intact.

*   Each active check has one row in the **Checks** panel and in its map popup. A cleared row
    shows DONE with a grey checkmark, and its map marker turns grey. Any other row shows its
    reachability with a word, a shape and a colour. OPEN with a green circle is reachable in
    the seed's logic, LOCKED with a red crossed square is blocked, and UNKNOWN with a blue
    diamond means the tracker can't tell. Completion is tracked apart from reachability:
    clearing a check never changes whether it is reachable.
    The pack knows no out-of-logic routes, so it never shows yellow (sequence break).
*   The status line counts cleared checks against active ones, then the remaining checks by
    state. Inactive checks are hidden: the locker check appears only with **Extra pickups**.
    A check excluded from progression placement stays visible while it is active.
*   For manual tracking, click **Extra pickups** to match the seed's option. Left-click a row,
    in the panel or a map popup, to mark the check cleared, and right-click it to undo.
*   For direct tracking, click **AP** and enter the room address, slot name and optional
    password. Each connection replaces the checked state and the setting with the room's
    snapshot; clicks on rows don't change it. The tracker keeps the last room snapshot when
    disconnected. To start over manually, disconnect, reload the pack with **Ctrl+F5**, and
    clear the saved state with **F5** if needed.
*   The pack shows no rewards: no item tally, location contents or placement data. It only
    counts receipts of items that a check's rule requires, each receipt index once. The preview
    has no item gates, so it shows none; a required Seal (#120) will appear there.
*   An **Incompatible slot data** warning means the seed's availability is unknown. Every
    potential check shows UNKNOWN until a compatible room connects. A room that doesn't list an
    active check also leaves that check UNKNOWN.

## Build and verify

From the repository root with Python 3.11+ and Lua on `PATH`:

```sh
python poptracker/package.py
python poptracker/tests/test_pack.py
```

`--output` selects an archive path. `--projection` packages a given `tracker.json` instead;
the tests use it for synthetic item gates. Packaging regenerates the [shared tracker
projection](../data/README.md) in a temporary directory and packages it with runtime mappings
derived from it. The original PNG artwork shows the area’s rooms, passages and named checkpoints.

For a clean-install smoke test, copy the built ZIP into a fresh PopTracker profile and open each
variant. Test mouse input offline and connect to a real Archipelago room or use the local
protocol fixture below. The fixture requires Python's `websockets` package.

```sh
python poptracker/tests/room.py sequence 38278
poptracker --load-pack code-vein-underground --pack-variant map \
  --ap-host ws://127.0.0.1:38278 --ap-slot Tracker
```

The `sequence` room serves successive connections of the same tracker. It closes each one,
and PopTracker reconnects on its own. First comes the default seed: Add4 DONE, three rows OPEN,
the locker hidden, then First chest DONE after four seconds. The same seed again leaves the
same state. The extra seed shows UC4 DONE, four OPEN rows with the locker, and Extra pickups
on. An incompatible room shows the warning and five UNKNOWN rows. The extra seed again
restores its state. `default`, `reconnect`, `extra` and `incompatible` serve one of those
rooms to every connection. Repeat with `--pack-variant checks`.
