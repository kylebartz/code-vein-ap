# Code Vein Underground tracker

Install [PopTracker 0.36.0 or newer](https://github.com/black-sliver/PopTracker/releases).
Copy `code-vein-poptracker-0.1.0.zip` into its `packs` directory or drop the ZIP onto the
PopTracker window. Open **Load**, select **Code Vein - Underground**, then choose
**Underground Map** or **Items Only**. The ZIP stays intact.

*   For manual tracking, left-click an item to add a receipt and right-click to subtract one.
    Click **Extra pickups** to match the seed's option. On the map, open a check marker and click
    the circle beside the check to clear it. Right-click its checkmark to undo. The labels identify
    the checks and nearby landmarks. Each popup also labels the check as OPEN (reachable),
    LOCK (blocked), ? (unknown) or DONE (cleared). Enlarge or zoom the map if needed.
*   For direct tracking, click **AP** and enter the room address, slot name and optional
    password. Each connection replaces the tally and checked state with the room's snapshot
    and item history. Repeated receipts of the same item count separately. The tracker keeps
    the last room snapshot when disconnected. To start over manually, disconnect, reload the
    pack with **Ctrl+F5**, and clear the saved state with **F5** if needed.
*   A room snapshot counts server receipts. A different character save, offline play or item
    delivery delays can make the visible in-game inventory differ.
*   Extra pickups controls the locker check. Excluding a check from progression placement
    leaves it visible when active. The pack never requests placement data. The preview has no
    item gates. The map shows the parking passages, lower caverns and an Outer Crossroads inset.
*   An **Incompatible slot data** warning means the seed's availability is unknown. The map
    shows potential checks in the unknown state and waits for a compatible connection before
    applying room progress.

## Build and verify

From the repository root with Python 3.11+ and Lua on `PATH`:

```sh
python poptracker/package.py
python poptracker/tests/test_pack.py
```

`--output` selects an archive path. Packaging regenerates the [shared tracker
projection](../data/README.md) in a temporary directory and packages it with runtime mappings
derived from it. The original PNG artwork shows the area’s rooms, passages and named checkpoints.

For a clean-install smoke test, copy the built ZIP into a fresh PopTracker profile and open each
variant. Test mouse input offline and connect to a real Archipelago room or use the local
protocol fixture below. The fixture requires Python's `websockets` package.

```sh
python poptracker/tests/room.py default 38278
poptracker --load-pack code-vein-underground --pack-variant map \
  --ap-host ws://127.0.0.1:38278 --ap-slot Tracker
```

Expect two Awake MJ018 receipts, cleared Add4 and first chest, two remaining checks and
the locker marker hidden. Disconnect and reconnect to check the same tally. Run a second
fixture with `extra` on another port and connect the same loaded tracker to it. Expect one
Antique Coin receipt, cleared UC4, four remaining checks and a visible locker marker.
Use `incompatible` to check the warning and unknown markers, then reconnect to a compatible
room. Repeat with `--pack-variant items` to check the compact panel.
