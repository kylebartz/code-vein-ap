# Underground PopTracker pack

The [pack](../poptracker/README.md) uses the #73 tracker projection and slot-data contract.
Its two Awake pickups have independent check markers. The map
uses an original overhead schematic with walkable passages, a separate Outer Crossroads
inset, and distinct links for floor changes. The evidence for placement names and relative
levels is in [the Underground check journal](checks-rcu.md) and the #72 census placements.
The [walkthrough](https://www.gamepressure.com/code-vein/ruined-city-underground-part-1/z0ca7e)
describes the first chest fork, locker corridor and shortcut.
The [DS3 tracker](https://github.com/TVV1GK/DS3_AP_Maptracker) informed the map-first layout
with a compact panel below it.

PopTracker 0.36.0 loads the root-level manifest directly from the archive. Its Archipelago
clear handler runs with the room's checked and missing lists available. The pack resets
checked state and applies checked locations in that handler. Location exclusion from
progression placement does not change the active location list.

## Check state (#128)

Verified in PopTracker 0.36.0 (Linux build, private Xvfb, loopback room) on 2026-12-27.

*   **Rows.** Each check is a Lua item (`check_<key>`), listed in the panel and hosted by its
    location's only section (`item_count` 0). The section shows its access requirements as
    its name. The row holds completion as its `cleared` property and provides its code only
    when cleared. PopTracker then greys the marker: a cleared section with a hosted item
    stays colored until that item provides its code (`trackerview.cpp`, 0.36.0). Left- and
    right-click in the panel or the popup mark and unmark it without a room. The row's
    `SaveFunc` keeps the manual state.
*   **Reachability.** `Access` (`^$Access|<key>`) never reads completion. Normal is green
    and OPEN, None is red and LOCKED, Inspect is blue and UNKNOWN. Each state has a shape:
    circle, crossed square, diamond, and a grey checkmark for DONE. Inspect covers
    incompatible slot data, a rule naming an unknown item or count, and an active check the
    room doesn't list. No verified out-of-logic route exists, so no rule returns
    SequenceBreak and the pack shows no yellow.
*   **Receipts.** Only items that some location's `requires` counts get a counter, and only
    their receipt indices are counted, each once per room snapshot. The preview's rules are
    empty, so the shipped pack has no item objects. Its layouts show only check rows, the
    status line and the Extra pickups setting. Ordinary receipts can't change any state.
*   **Visibility.** A feature-gated check is hidden and its row blank while the feature is off.
    The setting follows the slot data in a room and the toggle in manual play.

The [callback test](../poptracker/tests/test_pack.py) packages fresh ZIPs and runs
`init.lua` from them in both variants against the PopTracker callback surface. The shipped
pack covers manual marking, the room snapshot, checked updates, ordinary receipts,
reconnect, an omitted check, a seed change and six kinds of unrecognized slot data. Two
synthetic projections put rules on Oliver: two Awake MJ018 and one Antique Coin, and an
unknown item. They test counted AND requirements and unknown rules. Seven mutations of the
runtime or packager each failed it:

| Mutation | Failed at |
|---|---|
| a cleared check reports blocked | completion changes reachability (shipped) |
| the feature is ignored for visibility | the status counts (all scenarios) |
| receipt indices are not deduplicated | the counted AND (gated) |
| an active check the room omits counts as reachable | the omitted check (shipped) |
| every catalog item gets a counter | no receipt counters (archive, shipped, gated) |
| a click marks a check while a room is loaded | the room decides completion (shipped) |
| any receipt blocks every check | an ordinary receipt changed a row (shipped, gated) |

The [loopback room fixture](../poptracker/tests/room.py)'s `sequence` scenario serves
successive connections of one tracker and closes each after a few seconds. PopTracker
connected five times in each variant, reconnecting by itself four times. Screenshots of the
installed ZIP showed the expected rows and status line in both variants:

| Phase | Rows | Status |
|---|---|---|
| manual start | four OPEN, locker hidden | Manual · 0/4 cleared · 4 reachable |
| default seed | Add4 DONE, three OPEN | Room · 1/4 cleared · 3 reachable |
| its RoomUpdate | First chest DONE | Room · 2/4 cleared · 2 reachable |
| reconnect, same seed | unchanged | Room · 2/4 cleared · 2 reachable |
| extra seed | UC4 DONE, four OPEN with the locker, setting on | Room · 1/5 cleared · 4 reachable |
| incompatible data | five UNKNOWN, blue markers | Incompatible slot data · availability unknown |
| extra seed again | as before | Room · 1/5 cleared · 4 reachable |

The default seed replayed four receipts with overlapping indices, and the extra seed sent a
coin. Neither showed anywhere. Manual clicks in the map variant marked Oliver and the locker
DONE with grey markers. A map popup hosted the DONE row. Right-clicking the row restored
OPEN. Blocked rows were seen only in the callback test, because the preview has no gate.
With the previous layout, [#79's generated-room comparison](ap-test-rig.md#generated-rooms)
found that every active check was reachable from the start in both seeds, matching the spoiler.
