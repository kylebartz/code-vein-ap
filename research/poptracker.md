# Underground PopTracker pack

The [pack](../poptracker/README.md) uses the #73 tracker projection and slot-data contract.
Its two Awake pickups have independent check markers. Its Underground Map variant shows the
area as the game's own map screen draws it, rendered from the game's radar meshes into a
bundle that packaging requires ([below](#map-129)). Without a bundle the pack keeps its
original overhead schematic, a placeholder never to be distributed. The evidence for placement
names and relative levels is in [the Underground check journal](checks-rcu.md) and the #72
census placements.

PopTracker 0.36.0 loads the root-level manifest directly from the archive. Its Archipelago
clear handler runs with the room's checked and missing lists available. The pack resets
checked state and applies checked locations in that handler. Location exclusion from
progression placement does not change the active location list.

## Check state (#128)

Verified in PopTracker 0.36.0 (Linux build, private Xvfb, loopback room) on 2026-12-27.

*   **Rows.** Each check is a Lua item (`check_<key>`), listed in the panel and hosted by its
    location's only section (`item_count` 0); the map variant has its own sections since #129
    ([Pack](#pack)). The section shows its access requirements as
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

## Oliver Seal (#120)

The pack has a toggle for each packaged feature, now **Extra pickups** and **Oliver Seal**,
and one receipt counter, Seal: Oliver Collins, the only item a rule names. A requirement on an
item whose feature is off is dropped, as in the world. The
[callback test](../poptracker/tests/callbacks.lua)
runs the shipped pack through four room snapshots (gated or not, Seal received or not): only
a gated room without the Seal blocks Oliver, the same table as the
[world test](../apworld/tests/test_underground.py), and it holds after Oliver's check is
cleared by the room and after eight ordinary receipts. A repeated receipt index counts once,
a reconnect starts from no Seal until the replayed receipt arrives, and a data version 1 room,
a missing or non-boolean `oliver_seal` show unknown and count no Seal. Oliver's map section
names the rule and its setting. Making the pack always require the Seal, or never, failed the
test. Counting receipts without the slot-compatibility check failed the incompatible-room
assertion (`callbacks.lua:421`) in both variants.
See [the release pack](#release-pack-80) for the live run.

## Release pack (#80)

A release ships `poptracker/package.py --public`: Checks Only alone, without the map variant, its
route, the placeholder image or a bundle's map, so no drawn or placeholder art leaves the
repository. The ZIP of a release set (`0.1.0-preview.1`, commit `ed297a5`) was put, from the set
alone, in the `packs` folder of a clean PopTracker 0.36.0 profile (own home, its update check
off) on its own Xvfb display inside a network namespace with no interface up, with no Wayland
display, and loaded with `--load-pack code-vein-underground --pack-variant checks`. It found the
ZIP in `packs`, loaded `checks/layout.json` and the tracker ("Tracker loaded!"), and its window was
"PopTracker - Code Vein-Checks Only". Its community pack list request failed ("Network is
unreachable"). Not seen: the rows themselves (no capture tool offline), and a room connection;
the pack's Lua tests drive the same Checks Only bindings from the public ZIP.

On 2026-12-29 the integrated preview (`dev-b59900753877`) ran in clean PopTracker 0.36.0
profiles on private Xvfb displays. In manual mode all four rows read OPEN. With only
loopback up, the scripted room sequence showed 1/4 cleared, then 2/4, still 2/4 on
reconnect, then 1/5 with the Coin, five UNKNOWN rows for incompatible data and 1/5
again on recovery.

A separate run used MultiServer 0.6.8 and a solo room generated with the preview's
apworld (seed 77, Oliver Seal on). PopTracker connected as CodeVein. At 0/4, Oliver was
LOCKED and the other three rows were OPEN. A scripted player checked Lower cavern
(611001) and received the Seal (610004) at index 0. The next capture showed Lower
cavern DONE, one Seal, Oliver OPEN and 1/4 cleared. No game client ran in this test.

## Map (#129)

Checked on Steam 1.53.93354 with PopTracker 0.36.0 (Linux build, private Xvfb), December 2026.

### Source

The map screen draws each area from static meshes named `SM_Radar_AssetLayout_<area>_<n>`,
placed in world coordinates. The census extractor (`task census-extract`) reads their first
level of detail as triangles into `local/census/radar.jsonl` (164 meshes), and the placed
doors, ladders and mist walls (`SingleDoorBase`, `LadderBase`, `SlidingLadderBase`,
`MistWallBase`) into `features.jsonl` (323); the Mistles (`CheckPointBase`) come from its
`actors.jsonl`. The Underground is the six
`SM_Radar_AssetLayout_St02_01` to `_06`: 607 triangles. Two extractions were byte for byte
identical; the extractor's `actors.jsonl` was unchanged by the addition.

The meshes are in the running game's coordinates; each placement of the Underground's levels
is in its level's, 40000 lower (#9's live positions against the census, all 38 placements of
the area). The floor of the meshes lies 40 to 110 above the actors standing on it. X and Y
agree.

### Drawing

`tools/radar_map.py` draws the meshes from above with `poptracker/maps/underground.toml`:
turned 180 degrees (world +X down), as the game's map screen shows the area (compared at the
design review), 1017x1300 with 36 pixels of padding, about 0.061 pixels per world unit.

*   **Floors** are filled by height, slopes and stairs striped across the climb. Overlapping
    floors (700 to 900 apart in the Underground) are drawn lowest first.
*   **Walls** are drawn where a floor ends: an edge no other triangle shares, with no floor at
    about its height (within 250) just beyond it. A wall under a higher floor is left out; one
    above a lower floor gets a dark casing on its outer side, which separates a bridge from
    the floor beneath. Breaks and stubs of 40 units or less along one edge are closed or
    dropped: they are where sections overlap or an inner edge meets the outline.
*   **The image** is drawn four times larger with opaque shapes and averaged down, so each
    edge is smoothed once: joins show no doubled dots and neighbouring triangles no seams.
*   **Features** each have their own shape: a gold diamond for a Mistle, a bar with end stops
    for a door, an upright ladder with four rungs. Mist walls (attached to their gate) are not
    drawn. Nothing shows a lock, direction or requirement.

The design follows the reviewed references ([Dark Souls III](https://github.com/TVV1GK/DS3_AP_Maptracker),
[Lies of P](https://github.com/CaFlavien/Lies-of-P-Poptracker)): dark background, flat floors
with a thin continuous outline. It was reviewed privately in five rounds (map alone at its
aspect, native marker popups, 30-pixel markers, glyphs, outlines) before replacing the
artwork. Larger images were compared in PopTracker: the same map at 2600 and 3900 pixels high,
every size scaled with it. PopTracker shrinks the map without smoothing (about 370 pixels high
in its default 600x400 window), so the larger images broke thin walls and ladder rungs at the
default size and showed nothing more in a 1600x1000 window. 1300 is kept: 98 KB, two seconds
to draw.

### Doors

A door's origin is its hinge, at one side of the gap, and its leaf spans its own yaw. Sampling
the radar floor at each door's height (within 300) along the yaw and across it showed the
passage running across the yaw at all six Underground doors. `place_doors` moves each door to
the middle of the run of floor along its yaw nearest the hinge (within 300); the bundle records
each gap:

| Door | Gap middle from the hinge | Gap width |
|---|---|---|
| `BP_SingleDoor_Pull_Parent_St02_2` | -110 | 170 |
| `BP_SingleDoor_Pull_Parent_St3_5` | -95 | 80 |
| `BP_SingleDoor_Push_Parent_St02_01_9` | -100 | 90 |
| `BP_SingleDoor_Push_Parent_St02_02_2` | -85 | 120 |
| `BP_SingleDoor_Push_Parent_St02_2` | -110 | 110 |
| `BP_SingleDoor_Push_Parent_St02_3` | -80 | 150 |

`Push_St02_02_2` is on a passage above a lower floor; its own height's floor is clear. The
radar floor is narrower than the walkable floor, so a middle can be off by a few tens of units.
Push and Pull name the door's swing only: no one-way or key rule is read from them.

### Map calibration

Each marker is at its check's actor (`game_key`) unless the configuration sets another actor or
a shift, with its reason. Distances are in world units against the radar floor at the actor's
height:

| Check | Placement | Floor under the marker |
|---|---|---|
| First chest | its chest | 15 beside the floor's edge: the chest stands against the wall |
| Add4 (Locker passage end) | its pickup | 40 beyond the passage's drawn end |
| UC4 (Lower cavern) | its pickup | on the floor, 69 below it |
| Oliver Collins | the boss area `BP_BossArea_St02` that starts the fight, moved [340, -210] so it doesn't hide the boss Mistle | on the arena's floor, 65 below it |
| Coin (Between lockers) | its pickup moved [0, 290]: it stands in the locker row (Y -3923) beside the passage (floor Y -3720 to -3550) | on the passage, 37 below it |

At the default window a marker is about 8.5 pixels; the 15 and 40 are 1 and 2.5 pixels, inside
it. Hovering each of the five opened its popup and clicking its row marked it, with 30- and
26-pixel markers alike; 30 is kept. The bundle's markers didn't move when the drawing changed.

The positions say where a check is, not that it can be reached: the floor, approach and wall
side were read from the meshes, not walked for #129 (no live access during it). #9's live
pickups and the check journal remain the evidence that each was reached.

A private mockup of all 34 core positions of #124 (27 ground items, six chests, Oliver), from
the census only, found three pairs of markers overlapping at 30 pixels, one over a Mistle, 18
positions 20 to 260 from the radar floor, and the exit pickup UC5 (`St02_St05_GameBP`) outside
the six meshes. #124 must place those: none is in the pack.

### Bundle and packaging

`task radar-map` writes `local/poptracker-maps/code-vein-poptracker-maps-<name>-<version>.zip`
holding `bundle.json` (format 1, version, provenance, each map's image size, marker size,
markers and source: build, meshes, triangle count, features, door gaps, configuration
SHA-256, and each file's SHA-256) and the PNG. The same census and configuration give the same
bundle byte for byte. Its provenance says the map is drawn from the game's own meshes and that
redistributing it is the project's planning assumption, not a verified permission.

`poptracker/package.py --maps <bundle>` checks the format, the file list, each SHA-256, each
PNG's size and a marker for every check, then packages the image, the markers, the marker size
and `maps.json` (version, the bundle's SHA-256, provenance, source). A missing or invalid
bundle stops it with exit 1 and no archive. The ZIP holds no mesh, census or other extracted
data.

### Pack

The map variant is the map alone at its aspect. Each check is a plain section of its marker,
named only for a rule, which PopTracker marks itself; `init.lua` keeps the sections and the
check rows in step both ways and puts a room's click back. The pack settings (PopTracker's
settings button) hold Extra pickups and, for incompatible slot data, "Can't read room settings.
Check tracker and world versions." Checks Only keeps #128's layout.

The ZIP built from the bundle was checked in PopTracker at 600x400 with the loopback rooms:

| Run | Seen |
|---|---|
| manual | four markers, the Coin hidden; the popup's row marked and unmarked the chest; Extra on showed the Coin |
| relaunch | the marks and the setting restored |
| default room | Add4 and the chest grey, Extra off; a click on Oliver put back |
| extra room | UC4 grey, the Coin shown, Extra on |
| relaunch after it | the room's snapshot |
| incompatible room | blue markers and the error line |

The callback test runs the map variant's sections both ways, and the pack test packages
made-up bundles: a valid one's image, markers and marker size, and a missing one and five
broken ones each failing. `tools/test_radar_map.py` draws made-up floors (walls, a bridge, a
door's gap, seams, the bundle). Every mutation of the checks, the drawing rules and the door
placement tried failed one of them.

### Open

*   No marker position was walked again for #129; their approach rests on #9.
*   Ladders are drawn upright whatever their facing; mist walls aren't drawn.
*   Shortcuts and exits show as their passages, doors and ladders only: none is marked as a
    shortcut or an exit, since none was verified as one (removed at the design review).
*   The radar floor is narrower than the walkable floor; its outline keeps the mesh's own jags.
*   Captures used PopTracker's software renderer; a GPU renderer may shrink the map otherwise.
*   Redistribution of the drawn map is an assumption, not a verified permission.
*   #124's further positions: overlaps, the Mistle, positions off the floor, UC5 off the meshes.
