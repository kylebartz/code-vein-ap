# Underground PopTracker pack

The [pack](../poptracker/README.md) uses the #73 tracker projection and slot-data contract.
Its two Awake pickups have independent check markers and share a receipt counter. The map
uses an original overhead schematic with walkable passages, a separate Outer Crossroads
inset, and distinct links for floor changes. The evidence for placement names and relative
levels is in [the Underground check journal](checks-rcu.md) and the #72 census placements.
The [walkthrough](https://www.gamepressure.com/code-vein/ruined-city-underground-part-1/z0ca7e)
describes the first chest fork, locker corridor and shortcut.
The [DS3 tracker](https://github.com/TVV1GK/DS3_AP_Maptracker) informed the map-first layout
with a compact item panel below it.

PopTracker 0.36.0 loads the root-level manifest directly from the archive. Its Archipelago
clear handler runs with the room's checked and missing lists available. The pack resets
counters and applies checked locations in that handler. Duplicate receipt indices have no
effect within a replay, and a new room snapshot clears the index set. Location exclusion
from progression placement does not change the active location list.

The [callback test](../poptracker/tests/test_pack.py) extracts a fresh ZIP and exercises both
variants' manual and room logic. Removing receipt-index deduplication caused the test to fail
in both variants. The tests assert the exact visible set and empty-inventory access for
every active check against #77's generated-world examples for both options. Forcing Add4
to be blocked failed the access assertion in both variants. A synthetic AND rule tests counted
requirements because the current preview has no item gates.

The [loopback room fixture](../poptracker/tests/room.py) supplies ordinary Archipelago packets
for the clean-install ZIP smoke test on Linux/Xvfb. The installed pack displays two Awake
receipts and two remaining default checks after overlapping history and a room update.
The option-enabled slot has one coin receipt, four remaining checks and a locker marker.
The incompatible slot clears the previous tally and shows unknown availability. The generated
multiworld, live game and tracker comparison remains #79.
