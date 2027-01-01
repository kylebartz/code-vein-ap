# Local Archipelago delivery rig

Verified against Archipelago MultiServer 0.6.8
([54803be0](https://github.com/ArchipelagoMW/Archipelago/tree/54803be064fc7e80c4628777ed0b46a9390f255f))
on Linux with Python 3.13.18. The fixed multidata follows the server's format 3 loader and
embeds its own game data package. A built-in world's randomized placements would require choosing
a suitable seed and looking up checks before each scenario. The fixture gives #18 the same three
locations in the same two slots on every run.

The [client design input](archipelago-client.md#5-testing-strategy) calls for a real local server
and a scripted slot. The pinned
[game-mod-libs specification](https://github.com/kylebartz/game-mod-libs/blob/83c54b8099c37cb559f0d1267f45861aefd60d0e/archipelago/SPEC.md)
governs how the client handles the resulting stream. The rig's probe requests the same handling
mask (7) as the library client, including own-world items.

## Wire evidence

Following the [setup instructions](../tools/README.md#archipelago-delivery-rig), run:

```sh
task ap-test-rig AP_PYTHON=local/ap-test-rig/venv/bin/python -- smoke
```

```text
Checked location 591002
ReceivedItems index=0: [(590001, 591002, 2)]
Checked location 591003
ReceivedItems index=1: [(590001, 591003, 2)]
ReceivedItems index=2: [(590002, 591001, 1)]
ReceivedItems index=0: [(590001, 591002, 2), (590001, 591003, 2), (590002, 591001, 1)]
```

Tuples are (item ID, source location, finder slot). The two remote checks deliver the
same item ID at different indices. The own-world scout returned item 590002 for slot 1.
The subsequent check from that slot
produced a receipt with finder 1 and the server
acknowledged location 591001. After closing and reopening the WebSocket on the same
seed and slot, `Connected.checked_locations` contained 591001. The reconnect packet
started at index 0, so its offsets 0, 1 and 2 were the same receipts as the live
packets at indices 0, 1 and 2. The server then closed.

## Remote checks

MultiServer 0.6.8 on Linux, Python 3.13.18, pure Python location store. The
[server implementation](https://github.com/ArchipelagoMW/Archipelago/blob/54803be064fc7e80c4628777ed0b46a9390f255f/MultiServer.py#L1171-L1202)
selects locations by **recipient** for `!collect` and by **source world** for `!release`.
The recipient's own locations can be included. Each command has its own permission. A room
can disable it, allow it before or after goal, or run it automatically at goal.

To reproduce, use a separate copy of the two-slot fixture above with the following
`locations` mapping in the multidata. Keep the original #19 fixture unchanged. Start a
fresh server with `--collect_mode goal --release_mode goal`, both clients using mask 7.

| World | Location | Item | Recipient |
|---|---|---|---|
| Vein (1) | 591001 | 590002 | Script (2) |
| Vein (1) | 591002 | 590001 | Vein (1) |
| Script (2) | 591003 | 590001 | Script (2) |

1.  Connect both slots. Script sent `!collect` through `Say` before goal and was refused.
    After `StatusUpdate` with status 30, the same command succeeded. Vein received
    `RoomUpdate.checked_locations` with `[591001]` twice without sending a check.
2.  Reconnect both slots. Vein's `Connected` listed 591001 checked and 591002 missing.
    Script's `ReceivedItems` replay started at index 0 with locations 591001 and 591003.
3.  Send a duplicate `LocationChecks` for 591001 from Vein, then report Vein's goal and
    send `!release`. Vein received `[591002]` followed by `[591001, 591002]`. On reconnect
    both were checked, Script's two receipts were unchanged and Vein had one receipt for
    591002. The duplicate check yielded no second item.
4.  In a fresh room, connect only Script, report its goal and collect. Vein's first
    connection already listed 591001 checked and 591002 missing.

The [protocol](https://github.com/ArchipelagoMW/Archipelago/blob/54803be064fc7e80c4628777ed0b46a9390f255f/docs/network%20protocol.md#roomupdate)
allows partial updates. An update can also repeat known IDs. The pinned
[client](https://github.com/kylebartz/game-mod-libs/blob/83c54b8099c37cb559f0d1267f45861aefd60d0e/archipelago/src/client.cc#L842-L856)
merges server checks and emits `CheckConfirmed` only for newly confirmed local log entries.
Use `Collected(location)` for world state. A confirmation listener alone misses remote checks.
Server-only checks live in session memory and can be learned again on connection. Inspecting
chat text or the item stream cannot identify every checked location in our world.

This probe used two Python clients. The generated world, the game and the tracker are in
[Generated rooms](#generated-rooms). Issue #95 covers in-game suppression and preserving
independent story events.

**In the mod (#95, portable only).** The rules the AP layer gives `cv/` are rebuilt every field
tick, and the input hooks read the current tick's rules, so each interaction is decided on what
the client knows at that moment. A remote check changes no rule: a remotely collected Add4, UC4,
Coin or first chest stays `kReplace`, and Oliver stays replaced. Tests in
`tests/ap/delivery_test.cc` ("Remote checks") use room d's shape (Add4, the chest and Oliver hold
Script's items; UC4 holds Vein's own) on the library's fake server:

*   `!collect` of Add4 and the chest during play, repeated, and of Oliver on the server while the
    client is dropped; all three are listed checked on the reconnect. The mod reports no check and
    no goal. It grants nothing and shows no notice. UC4 stays Vein's own check and gives its item
    once.
*   A real take, opening and win after the collect: each is still reported to the library as a
    local check (a duplicate on the server). None gives an item or an outbound notice. Only the
    win reports the goal, once.
*   A released own item: given once as the server's receipt if that comes first. If the location
    is checked with no receipt yet, nothing is given until the take (a Found item) or the receipt,
    and the other is absorbed. A checked location is never taken for a receipt the save already
    has.

Each was red once against a mutation: an outbound notice for a collected location, a collected
placement left vanilla, a collected placement's take not reported, and a check reported from the
update alone. A live update that arrives after a take is a race the take wins: the client shows
the notice for a collection it saw first. The tests avoid the race by listing those checks at
connection.

**Ground prompts and empty chests (#95, portable).** Only ground items enter the hide list.
The game keeps the first chest's `Open` prompt and controls its animation and saved hold. The
[award guard](chests.md#the-guard) still withholds the Heavy Axe. On a real opening the mod reads
`Collected` before `Check` to suppress a repeat outbound notice. A released own item still comes
through the library. A fresh offline client knows only its local check log until it reconnects.

The fake server tests a live update for Add4 and the chest together. After the hide job, only
Add4 is hidden. Repeated opening evidence and field re-entry leave one local report, no grant
and no notice. With the chest checked at connection and its own indexed Heavy Axe already
applied, opening it leaves one grant. The earlier chest test covers opening first and the
UC4 release test covers both orders. These tests inject events and observe the requested
triggers. They cannot prove the prompt, collision or animation.

**Field entry and reload (portable).** The full native and TSan suites initially timed out
waiting for Add4. The fake game starts empty for each case, but `ap::Stop` leaves the
process's `Saves` object alive, including the last hide set and in-field bit. If that same
set returns before the next poll, the job sees no change. The remote fixture now ticks once
outside the field before entering. A real reload loads a fresh DLL copy (game-mod-libs
`host/host.cc`, `Load`). Its `Saves` starts empty. The verified snapshot and any held trigger
records live separately in host state.

In three separate test processes with Add4 and the chest already checked, only Add4 was
hidden and the chest stayed replaced. One entered from the title. Two started in the field
without a load event, using the first run's save ID and verified snapshot record. One also
started with a chest listed as hidden by the old build and showed it again. Without the
verified snapshot an in-field start cannot connect (`character.cc`, `SnapshotReady`).
These were fake game and loopback checks, without loading a DLL into the game.

### Collected triggers in a room (#95)

One Steam window (2026-12-29) on the exact `6a2192f` development build (`code-vein-ap.dll`
`a4cb8a75…`, host files unchanged, generation 0), the disposable T clone of #111's unbound
character with `archipelago.cfg` naming Vein, Offline (seen on each title, cursor parked, no
Online label), Steam Cloud off, no Frida, no press at any trigger. The room was room95 (seed name
85606265051996587371, `extra_pickups` true; Script's `!collect` checks Vein's 611000 Add4, 611002
first chest and 611004 Coin; Script's own 611003 is its world's), served fresh on 38281. Times are
Babylon's (caprica's run about 23 s behind, so the two line up to about a second).

1.  `before` read Vein's checked locations as `[]` before the forward or the game existed. The
    mod then restored slot 1 and logged "character bound to slot 1, 0 offline checks merged"; the
    server's `Connected` had the seed, `extra_pickups` true and no checks, and the mod sent no
    `LocationChecks`. Session quiet.
2.  `teleport 1 0`, then the first `perf` (this build, nothing collected yet): first tick of the
    load 62.5 ms (#89's 50 ms budget, recorded), tick work mean 33.5 µs over 7178 ticks from the
    title through the field's load, the queue's longest job step 10.1 ms in "Archipelago events"
    (at the binding, before any collect; over the 10 ms step ceiling, a job older than this
    change), no collected-trigger line. `goto coin`: untouched before and after,
    `Pick Up` on screen.
3.  One `collect` at the Coin. At 11:46:35.111 the mod logged one walk of
    `St02_Underpass_GameBP` (359 actors) in 237.3 µs, then "hid" for exactly
    `BP_FieldTriggerItem_Add4`, `FieldTrigger_Item_C11_12` and `BP_ItemBox2_1139`, nothing else.
    The capture (about 2.5 frames a second) shows `Pick Up` up to 11:46:34.870 and none from
    11:46:35.263; no notice or popup. The Coin read untouched, 0 items given, no goal line; the
    server sent `ReceivedItems` to Script only.
4.  One `goto heavy-axe-chest` while hidden: untouched before and after, no `Open` on screen.
5.  The forward alone was dropped and put back: "disconnected", then "connected as slot 1" once.
    The server's `Connected` listed `[611000, 611002, 611004]` checked once; no "hid" or
    "showed" line followed, the chest stayed untouched with no `Open`. `perf` over the 5319
    ticks since the first one (the collect, both moves, the drop and the reconnect): tick work
    mean 78.4 µs, the collected-trigger job's longest step 1.2 ms (0 steps over the 10 ms
    ceiling), the queue's worst tick 50.3 ms with 6 ticks over its 2 ms budget. Which work made
    that worst tick isn't shown: it is not the collected-trigger job's 1.2 ms step.
6.  `task game-test` once, its reload the window's only one: 15 of 16 suites; `performance`
    failed only on the first tick, 56.2 ms against 50 ms (#89, not retried; the load's own was
    62.5 ms). The queue's longest step after it was 3.8 ms. At 11:47:52.809 the unload "showed"
    the three; generation 1 reconnected and at 11:47:53.794 walked once (359 actors, 241.6 µs)
    and "hid" the same three. Afterwards the chest was untouched with no `Open`, 0 items given,
    0 declaration errors, no error line.
7.  Normal quit from the menu, Offline on the second title, Quit Game. With the game gone,
    `after` read `[611000, 611002, 611004]`. Over the window the server received no
    `LocationChecks` and sent Vein no items. The T saves were unchanged before the exit (no save
    or rest); restoration 190 of 190, diff 0 from both channels, Steam Cloud off, the lock
    released.

The walk is part of the job: 237 to 242 µs a level, once per change, within the job's longest
step of 1.2 ms. The queue starts no new step once a tick has used 2 ms, and one step may take at
most 10 ms (performance.md); the job's step was within both. The polled read every 30 ticks and
the per-tick check are not timed on their own. As context, not a measured difference: #113's
window 5 (room `c`, a build without this change) ran the same Continue, binding and
`teleport 1 0` with tick work mean 33.1 µs over 10812 ticks
(`local/session-scripts/chest-rewards/live113/host5.log` in the main checkout), against 33.5 µs
here. After the run, review changed the code: an unreadable character slot now fails the job and
is logged once instead of retrying silently, and `HideCollectedTriggers` became
`SetCollectedTriggers`. These changes have portable tests only. Visual evidence covers only the
Coin (the capture) and the chest (screenshots); Add4's hide is shown only by its log line, as
nothing positioned there. Not run: a cold field
load with a collected placement, input while hidden, the 1 s between the shows at unload and the
hides after the reload (the screenshot came after). Evidence:
`local/remote-checks/ap/run/` (host log, mod logs, server transcript under
`local/handoff/wave10/room95/serve-*`, `game-test.log`, `perf-*.txt`, shots, manifests).

### Opening a remotely collected chest (#95)

Two Steam Offline windows on 2026-12-29 used development build `111dabc` (DLL SHA-256
`90f071b7e8cf35288ce2f4c1c7183b6410aa31f0929afd71154dc3bd203dce4f`). Each started at
generation 0 with a fresh T clone and fresh room95 (seed `85606265051996587371` as above).
Vein had no checks before forwarding. Each used Continue, one `teleport 1 0` and one guarded
`goto heavy-axe-chest` after confirming the Mistle position and a quiet session. Both ended
with normal field and title Quit, Cloud off and each restoration checked through both
channels (190 entries, zero differences). Host times below are from the game machine.

**First window stopped before collection.** A position read about 7.1 s after teleport
refused on the co-op guard. The session read about 240 ms later was quiet. A fresh settled
read passed without repeating the teleport. The timing does not establish the cause.
The chest was untouched with `Open` visible. The server wrapper exited unexpectedly with
status 143, without a traceback. The listener disappeared and the mod logged a disconnect at
15:05:20.449. The forward was still running. The transcript ended with no checks or awards.
No final query was possible. No collect, press or reload. First tick 65.2 ms.

**Second window.** The loopback server and forwards ran as bounded user services. After a
full settle, slot 1 was quiet with extra pickups enabled and no offline checks merged.

1.  With `Open` visible, Script issued `!collect` once. Vein's `RoomUpdate` listed
    `[611000, 611002, 611004]`. Script received the Juggernaut Sledgehammer (610002) from
    Vein's first chest (611002) once. Vein sent no check at collection. At 15:11:51.562 the
    mod walked 359 actors in 258.9 µs and logged hides only for Add4 and the Coin. The chest
    still read untouched and `Open` stayed visible.
2.  One E played the normal opening animation. At 15:12:26.807 the journal recorded one
    `ChestOpened` for `BP_ItemBox2_1139`, tick 7577, `State` 1, one `DA_WeaponArticle_Hammer_B`,
    empty flags and `withheld=1`. At 15:12:26.826 the mod sent 611002. The lid stayed open
    and the hold read opened. Separate 40-frame captures of collection and opening showed no
    reward row or popup. One frame before the press showed a brief blue overlay.
3.  Dropping and restoring the forward once reconnected slot 1 and confirmed 611002.
    The only reload was `task game-test`. Unload showed the two ground triggers and generation
    1 hid both again after 991 ms (359 actors in 246.2 µs). These hides are log evidence
    only. After reconnect and again after reload the lid and hold remained open. Across the
    reads from before collection through reload, both weapons, Awake and the Coin stayed at
    zero carried and stored, with zero observed gains.
4.  With the game gone, Vein still had exactly those three checks. The server saw three
    `LocationChecks` packets in total, each containing only 611002 (opening, reconnect and
    reload). There was no second award to Script, item to Vein or goal update.

**Independent tracker replay.** After shutdown, a separate offline replay fed Vein's
recorded snapshots and both checked `RoomUpdate` packets to PopTracker 0.36.0 under Xvfb
with the published Wave 11 Checks Only ZIP. The count went from 0/5 to 3/5 and stayed
3/5 on reconnect. First chest, Locker passage end and Between lockers showed DONE.
PopTracker never connected to the live game.

The first tick took 63.7 ms on startup and 55.3 ms on reload. The latter failed
`performance` against 50 ms (#89). We ran the suites once and 15 of 16 passed. The interaction sample
had six ticks over 2 ms (worst 50.2 ms), a longest queue step of 3.4 ms (Archipelago pickup
check), and field and chest input hook peaks of 155.2 and 144.0 µs against 10 µs. The award
guard took 200 ns. The level walk times above measure only the walks.

Evidence under `local/session-scripts/remote-checks/remote-checks/` in the interaction
worktree is in `ap/run/` and `ap-b/run/` respectively (handbacks, shots, manifests, logs and
the second window's `server-final.log`).

### Collecting the Coin at a visible prompt (#95)

A separate Steam Offline trial on 2026-12-29 used the same `111dabc` DLL as the second
chest window above (identical runtime at `14b97f6`), fresh T, generation 0 and fresh room95.
Script issued `!collect` once with `Pick Up` visible. At 18:06:34.537 host time the mod
walked 359 actors in 259.6 µs and logged hides only for Add4 and the Coin.

Frame 041 at 02:06:34.422 UTC was the last sample with the prompt. Frame 042 at
02:06:34.701 was the first without it. Frames 073 and 097 confirmed it stayed gone.
Frames 127 and 128 bracketed one foreground-guarded E press (100 ms requested,
02:06:58.7146157–02:06:58.8258368 UTC). The 212 frames showed the same foreground PID
and no pickup notice. Samples were 264–318 ms apart and could miss a shorter notice.
No field input hook fired. Whether the game consumed the press is unknown. The camera
faced a surface, so the frames establish neither mesh visibility nor animation.

Five stationary reads from before collection through settling were identical. The nearest
trigger at 300 cm, `FieldTrigger_Item_C11_12`, stayed untouched. All four items stayed at
zero carried and stored, with no gain. Final Vein checks were `[611000, 611002, 611004]`,
with zero local reports, goals or Vein receipts. No reload. Both titles showed Offline,
Cloud stayed off, normal exit returned 0 and both channels matched the full original
manifest after restore.

A separate isolated Checks Only replay showed 0/5 before collection, 3/5 afterwards
including Between lockers and 3/5 on replayed reconnect. The game stayed on generation 0.
Worst queue ticks in three intervals with development reads were 50.2, 50.8 and 54.6 ms.
Those timings cover the whole queue. The longest collected-trigger step took 1.2 ms.

Evidence from the connection menus trial is in `local/coin95/run/` (`observed`,
`frame-result`, `direct-e`, `after-e-perf`, frames and the five reads `precollect`,
`hidden1`, `hidden2`, `released` and `settled`) and `local/coin95/room95/serve-gkxliwal/server.log`.
See also `HANDBACK.md`, `room.log` and the before, after and reconnect images under
`replay/isolated/` in the run evidence.

**Remaining Steam checks.** Verify input consumption and mesh visibility independently.
Test UC4 separately. Race collection with button release in both orders. Compare holds, inventory,
notices, local reports, indexed receipts and room checks for foreign and own placements.
Check collection during disconnect, field re-entry and cold Continue before and after
reconnect. Check Oliver still needs a win. The open lid survived an in-field reload here.
Persistence across a new game process remains unverified.

## Holding an own-world item

A native Linux probe against game-mod-libs `83c54b8` used the setup from
`pickup_is_granted_once_and_the_server_entry_is_absorbed` in
`archipelago/tests/items_test.cc`. After `Found(500, 9, 1, 1)`, take one item and call
`MarkHeld` with its index, a temporary hold and the reason `unsafe`. The result was
`index=-1 accepted=0 held=0 pending=1`. The item remained pending at the front of the
queue. The library specification requires a way to hold this item.
[game-mod-libs #35](https://github.com/kylebartz/game-mod-libs/issues/35) added holds by
location (`MarkFoundHeld`), pinned with its binding size budget in #98
([Held Found budget](save.md#held-found-budget)). Delivery in #76 uses them.

## Open

*   Found offers use index −1 before their server receipt. This section's run used the Python
    probe on Linux; the game-side runs are in [Save, reconnect and
    rollback](#save-reconnect-and-rollback) and [Extended rooms](#extended-rooms).
*   Not run on Steam: a partial grant, and a stop during a save's file write.

## Client check sync

On Steam 1.53.93354, #75 used the same MultiServer on loopback through `bt forward`.
The client watches the verified Add4 placement in
[Ruined City Underground](checks-rcu.md), identified by level `St02_Underpass_GameBP` and
actor `BP_FieldTriggerItem_Add4`. This is the rig's `591001`. Its vanilla Awake MJ018 and
the rig's Test Own Reward are different items.

With no listener, the Offline character picked up Add4. The library's unbound log contained
`check 591001` before there was a server. The mod was hot-reloaded while still offline.
After the listener came up, Vein bound and merged one check. The MultiServer transcript showed
`LocationChecks [591001]`, an index 0 receipt for stand-in item `590002`, and a
`RoomUpdate` with `checked_locations [591001]`. The slot log contained one check and one
confirmation. Interrupting the forward disconnected the client. Restoring the forward
let the library reconnect and resend the check, and the server reported it as already checked.
The game's Quit Game transition detached the character and closed its connection.

With `Script` configured, the cold-loaded bound character still connected as Vein.
An unbound character with `Script` configured instead declined the binding and disconnected.
The server saw no check from Script. A second run bound Vein first, lost its forward, and
recorded Add4 in the bound slot's log. It then hot-reloaded before bringing the forward back
and received confirmation for 591001. An explicit unload left the host with zero hooks and
the server saw Vein disconnect. Loading the client again reconnected to Vein.

A separate run pre-checked Add4 on Vein using the rig probe before the game connected.
With the earlier `Collected()` shortcut, taking the native pickup produced a location
event but no local check entry. With the shortcut removed, taking it wrote one
`check 591001` line even though the server already knew it. Restarting MultiServer
without a saved room showed the client resend that check from its local log.

In the same process, returning to the title from game slot 3 disconnected Vein. The development
build at the time recognized legacy slot 2's
[zeroed carrier](save.md#character-snapshot-integration) and the live suites passed 16 of 16.
The shipping policy requires a character created with the mod active. A native probe showed that
assigning an ID to an existing character in memory could orphan its log on a crash before the first
snapshot. The final client refuses that character.

The library's fake-server regression used an unreadable slot log during first binding. The
failed merge kept the original unbound log and sent no check. After repair, a fresh client
opened the same unbound save and replayed its check exactly once to a fresh server.
A native short-write probe also verified that a failed atomic replacement left the slot log
free of checks from the failed binding.

At the same Underground starting Mistle, 10 seconds of idle tick work averaged 9.8 µs on
the pre-connection build and 14.4 µs while connected. The longest queued job step in those
samples was 96.1 µs and 99.1 µs respectively, both from the progress-table pass. The first
check-sync run's longest Archipelago queue step was 6.1 ms, within the 10 ms budget.

The check test leaves queued items in the library. Native reward suppression, restoring
collected actors from room state, and generated-room checks are later work.

The mod remembers rig evidence when a gain or hold establishes the pickup. A budgeted
game-thread job appends the check to the library log. The later `LocationTaken` journal event
waits for final observations. Native probes cover reload after the evidence and before that
event, flushing a pending check on character departure, refusal of the wrong slot with only
pending evidence, and a transient slot-read failure. Evidence with a validated save ID survives
reload and remains with the original character when another save uses that native slot. The
mod keeps unverified evidence only while observing the same field session, pending a valid
carrier read.

On Steam, Add4's gain published evidence 34 ticks before the hold. The pickup job appended
`591001` with the forward down in 3.3 ms at startup and 2.9 ms after hot reload, under the
10 ms job-step budget. Mean tick work during the pickup was 20.3 µs on the previous
journal-triggered build, then 19.8 µs at startup and 20.4 µs after reload. The live suites
passed 15 of 16. The first-tick budget failure also occurred on the baseline build and is
tracked in [#89](https://github.com/kylebartz/code-vein-ap/issues/89).

## Game delivery

Issue #76 maps the rig's items in `src/ap/include/ap/rig.h`: `590001` is a Regen Inducer and
`590002` a Queen Iron, one unit each. `590003`–`590005` (the factors and a limited stack) are
placed only by the [extended rooms](#extended-rooms).

**Portable coverage.** The fake-server and unit tests in `tests/ap/delivery_test.cc` cover a
game-limited partial stack (as `Classify`), a refused grant and a zero-add grant (each held and
retried), manual and automatic Regen, and the cap. They run on every `task test`, not in the game.

**On Steam.** On Steam 1.53.93354 a disposable copy of a mod-created Offline character bound to Vein
on a fresh room. The two Script checks each gave one Inducer: the first arrived in a packet at index
0, which the library labels catch-up, and the second as live. A hot reload between them gave nothing
again. With the forward down, the older file (N = 0) loaded, the Esc menu was opened and the forward
restored: nothing was given until the menu closed, then both Inducers, with one summary line. Taking
Add4 offline gave one Queen Iron from the cached placement beside the vanilla article; on
reconnection the receipt at index 2 was absorbed. After a native save and a cold Continue the
inventory matched and nothing was given again.

The prologue's character does not keep what it is given ([granting.md](granting.md#timing)), so
deliveries wait there. With the wait, three items stayed in the library through the prologue and
arrived once after a checkpoint spawn, and survived a native save and cold Continue. Idle and
connected, tick work averaged 16.4 µs; while items waited it averaged 40.2 µs, and the longest
delivery step was 933 µs, within the queue budget. The in-game suites passed 16 of 16.

**Builds.** The first delivery ran on the branch before any live fix. A hot reload then added the
catch-up summary, which covered the rest of the Steam paragraph and the prologue loss. The prologue
wait was added next and covered its own check, the timing and the suites. A local probe build, never
committed, mapped `590002` to a Regen Activation Factor. With the room's option absent it gave the
factor as an article. It also ran the [4,096-byte hold](save.md#delivery-budget), and, by mistake,
the hot reload while three items waited in the prologue. These changes came after the live run and
were not run on Steam: file-local static functions for the release package check, server items
waiting for the mod's `Connected` event, the room's Regen option scoped to the connection and
cleared when a character leaves with it, one log line per hold and per repeated grant report, and
the tests that go with them.

## Save, reconnect and rollback

Issue #18 ran these with #76's delivery (146e54f) and this branch's rig catalog, which adds only
`590005`, on Steam
1.53.93354, Offline, with Steam Cloud off for the game. Each room used a disposable copy of the same
mod-created character, moved from the prologue to the Underground Entrance Mistle with `teleport 1
0`; it started with no rig items and one Needle of Unity. Inventory was read with the host's
`inventory`, the binding from `ValMap` (which holds the in-memory copy, written to disk only by a
save), and saves were made with the game's own `AppSaveManager:Save`.

| Case | What was done | Result |
|---|---|---|
| Same item twice | Script checks 591002 and 591003, both item 590001 | Index 0 (catch-up label) and index 1 (live) each gave one Inducer: 0 → 1 → 2; the binding went from applied 1 to 2 with a new fingerprint. |
| Hot reload | `bt mod reload` between the two receipts | The binding was restored (124 bytes); nothing was given again. |
| Offline pickup | Forward down, Add4 taken | The vanilla article and one Queen Iron; check 591001 queued, then confirmed on reconnect. The receipt at index 2 was absorbed: applied 3, no pickups, Queen Iron still 1. |
| Spent item, reconnect | One Inducer used through `CharacterHelper:ConsumeItem` (2 → 1), saved, forward dropped and restored | The server resent indices 0–2; nothing was given; Inducer 1, Queen Iron 1. |
| Completed save, cold Continue | The N = 3 save (applied 3, two Inducers, one Queen Iron) loaded against a fresh room | Nothing given again; inventory as saved. The fresh room was behind the save until the mod resent 591001's check: it logged "the room lost progress", then "room progress restored". |
| Older save | Only `GameData` replaced by the save taken at N = 1 (one Inducer, no Queen Iron); the room and the check logs at N = 3 | "Received 2 items while away": exactly indices 1 and 2 returned, Inducer 2 and Queen Iron 1. Add4, still in that world, gave only its vanilla article. A native save then wrote applied 3, nothing held. |
| Stopped before a save | The game process killed right after that catch-up, the file still the N = 1 one (hash unchanged) | On the next Continue the same two receipts returned once: Inducer 2, Queen Iron 1. |

The first room was a fresh one rebuilt in the same order, since the rig's server keeps no state
between runs. A stop in the middle of a save's file write was not tried: the two interruption cases
are before a save starts and after one has finished.

## Extended rooms

The [extended rooms](../tools/README.md#extended-rooms) place two Activation Factors (590003), an
Extension Factor (590004) and two limited stacks (590005), which `rig.h` maps to three Needles of
Unity: the census gives that article `MaxInventoryNumber` 1 and `bSendableToStorage` false.

| Case | Result |
|---|---|
| Manual room (option 0) | Activation 0 → 1 → 2 and Extension 0 → 1 as carried articles; both Regeneration levels stayed 0. |
| Auto room (option 1) | No articles. Heal level 0 → 1 → 2 (350 → 470 → 530 HP) and usage level 0 → 1 (3 → 4 charges); unchanged after a native save and a reconnect. |
| Limited stack, cap reached: 0 of 3 | With one Needle carried, the game added none (1 carried, 0 stored): held as temporary, "the game did not give the item". It was retried when the menu closed and on reconnect, each time with none added. The second receipt was held the same way; a native save wrote applied 5 with indices 3 and 4 held. |
| Over the carried cap with storage: 2 of 2 (development `give`, not delivery) | Two Activation Factors requested with two carried (cap 3): "added 2 of 2 (1 sent to storage)", carried 2 → 3, stored 0 → 1. |

**Cold Continue.** A second Steam window ran both rooms again on 3769c77, whose mod code differs
from 146e54f only in `rig.h`'s comment and `590005`. Each room started the same way. The rig's
server was started with that room's `--fixture`, so the room was fresh: it keeps no state between
runs, and the seed name is `CodeVeinDelivery` in both rooms. The save folder was then staged from
the same backup (`20261226-084650-auto`): its `CommonData` and slot 1 `GameData`, with the mod's
`archipelago` folder (check logs and item cache) deleted and the same `archipelago.cfg`. Both rooms
therefore used the same disposable character with save ID `91a31d3fc6f9d391`, bound afresh to slot
1, and the same three receipts gave both bindings the same fingerprint. The manual room's server was
stopped before the auto room was staged. In each room checks 591004–591006 were sent at the
Underground Entrance Mistle and a native save wrote applied 3, nothing held. Then the game process
was stopped and started again, with the rig's forward down, and the save was Continued. That shows
what loaded from the save on its own. The forward was then restored, the room still running, and
the server resent indices 0–2 in one `ReceivedItems` packet (the reconnect replay).

| Room | Before the stop (saved) | After the cold Continue, offline | After the reconnect replay |
|---|---|---|---|
| Manual | Activation 2, Extension 1 carried; both levels 0; applied 3, nothing held | The same | Nothing given; the same |
| Auto | No articles; heal level 2 (530 HP), usage level 1 (4 charges); applied 3, nothing held | The same | Nothing given; the same |

A successful partial grant (some but not all of the copies requested) is covered only by the
portable tests: spending the Needle to make room didn't work, because `ConsumeItem` returned true
and left it carried, and the census has no other article that is both limited and kept out of
storage ([granting.md](granting.md#limited-stacks)).

## Generated rooms

Issue #79 ran the packaged apworld, the PopTracker pack and the mod in two-slot multiworlds
from `task ap-generated-room` ([tools/README.md](../tools/README.md#generated-rooms)), with
Archipelago 0.6.8 at the rig's pin. Vein is the game; Script is a Python client. The same
`--seed` always gave the same seed name and placements (each room was generated three times):

| Room | Seed name | Vein's checks | Add4 (611000) gives | Script's checks for Vein | `!collect` can check |
|---|---|---|---|---|---|
| A (seed 79012) | 60093394692345760402 | 611000–611003 | 610002 to Script | 611000 → 610001; 611002, 611003 → 610000 | 611001, 611003 |
| B (seed 79003, `extra_pickups`) | 30521352773226340354 | 611000–611004 | 610002 to Script | 611000, 611001 → 610000; 611003 → 610001 | 611001, 611003 |

611000 is the Add4 pickup, 611001 UC4, 611002 the first chest, 611003 Oliver Collins and 611004 the
coin between the lockers (the catalog's keys). Steam, on the development build of this change, with
the disposable character from [Extended rooms](#extended-rooms) staged the same way (its
`archipelago` folder deleted) and `archipelago.cfg` naming slot Vein:

| Step | Result |
|---|---|
| Bind, room A | Unbound character, compatible slot data: "character bound to slot 1, 0 offline checks merged". |
| Script checks 611002, then 611003 | Awake MJ018 0 → 1 → 2. The first came as index 0 at connection ("received 1 items while away"), the second live at index 1: two identical items at distinct indices. |
| Add4 picked up in the game | `PickupEvidence BP_FieldTriggerItem_Add4`, then "sending check 611000" and "confirmed check 611000". Script's receipt 0 was 610002 from 611000, found by slot 1. |
| Script says `!collect` | Vein checked [611000, 611001, 611003] on the server and 611002 stayed missing. Vein's receipts were still indices 0 and 1, the mod logged nothing and the inventory didn't change. The tracker cleared UC4 and Oliver, leaving the first chest (one check remaining). |
| Forward dropped and restored | "disconnected", then "connected as slot 1". `Connected` listed the same checked and missing locations and resent indices 0 and 1; nothing was granted (Awake 3). The mod resent 611000 in `LocationChecks` (its log entry), and Script still had a single 610002 from it: a repeated check gave no second item. |
| Bind, room B | The same character, staged again, bound afresh. Script's 611000 was index 0 on the server; it was given (Awake 0 → 1) once the character left the prologue (where items wait) for the Underground. |

**Reload.** A second window ran the reviewed candidate (DLL SHA-256 `b1de52a3…86c2`, 5,051,392
bytes) in a fresh room A, with the same character staged the same way. Before it, neither slot had
a check or a receipt.

| Step | Result |
|---|---|
| Forward dropped, Add4 picked up, mod reloaded, forward restored | "check 611000 queued for reconnect"; the reload restored the binding (128 bytes, the queued check with it); on reconnect "confirmed check 611000" after one `LocationChecks`. Script: one 610002. Awake 1: the vanilla award. |
| Mod reloaded while connected, then Script checks 611002 | Reconnected and resent 611000; Script still had one 610002. The receipt (index 0) was given once: Awake 2, so the room's slot data was read again after the reload. |
| `task game-test` in the field | 16 of 16 suites passed (it reloads the mod: 611000 was resent once more, with no second item). The queue's longest job step, 3.9 ms (the character save hooks), exceeded its 2 ms per-tick scheduling budget but stayed within the 10 ms step cap ([performance](../docs/standards/performance.md)). |

At the end Vein had checked [611000] and had one receipt, and Script one: the server saw four
`LocationChecks`, 611000 three times (reconnect, both reloads) and Script's 611002.

**Final runtime.** The 16 of 16 above ran on `b1de52a3…86c2`, a candidate from before review
moved the matcher (one `IsAdd4Pickup` for both kinds of room) and split the decline message. A third,
focused window ran only the final build, with no reload and no game-test: DLL SHA-256
`F67F0E9F…7D22DF` (5,050,880 bytes), the same built and deployed, checked again before each Add4.
The character was staged afresh for each room, and each room was fresh.

| Room | Result |
|---|---|
| A, fresh (no prior `Connect`) | Bound to slot 1. Add4: "sending check 611000", "confirmed check 611000". Vein then had checked [611000]; Script's receipt 0 was 610002 from 611000, found by slot 1, and Script had no other. Neither the mod's log nor the server's names a 591xxx location. |
| The #19 rig (canonical, `checks=delivery-rig`) | Bound to slot 1. Add4: "sending check 591001", "confirmed check 591001". The server sent Vein receipt 0, 590002 from 591001, and the mod gave it once (`DA_Item_BuildUp_EnhanceWeapon_1`), next to Add4's own vanilla award (`DA_Item_BuildUp_EnhanceBc_1`). The mod's log never names 611000. |

The first staging of this window used a save backup that no longer existed. The script had already
emptied the save folder, so the game began a new game. Its terms dialog was left unanswered, the game
was closed with Alt+F4, and the save was staged again from an existing backup.

**Tracker.** PopTracker 0.36.0 (the pack's map variant, connected to the room as Vein) showed room A
before `!collect` with 2 Awake receipts, Add4 cleared, 3 checks remaining, extra pickups off and no
locker marker. After `!collect` it showed 1 remaining. Room B showed 5 remaining with the locker
marker and extra pickups on. The preview has no gates. The apworld's spoiler put every location in
sphere 0 (only the goal event in sphere 1) in both rooms, and the tracker marked every active
location reachable from both the empty inventory and the received ones: they agree.

**Reported in the game versus elsewhere.** In #79 only Add4 was reported from the game. Its
placement is the catalog's ground key `St02_Underpass_GameBP.BP_FieldTriggerItem_Add4`, matched
from the pickup evidence. Every other check in these runs came from Script, from `!collect` or from
the tracker's view of the server. UC4 and the locker coin were reported from the game later
(#109, below); the first chest and Oliver Collins have no in-game report yet: those sources are
left for M4's split (#20). The vanilla awards were separate from Archipelago: the C12 pickup on the
way gave its Loss Shard (S) and reported nothing (not a catalog location), and Add4 still gave its
own Awake MJ018 next to the check. That is why Awake reached 3 with two receipts: suppression is
in #95.

Add4 is behind the Underground's first enemies. The run reached it from the Start Mistle by moving
the player there with a one-off Frida `K2_SetActorLocation`: the census's X and Y matched the world,
but the level's world Z was about 40,083 above the census value (the census Z killed the
character).

**Ground placements (#109).** The mod now reports each catalog ground placement by its own key
(`ap/generated.h`, `GroundPickup`): Add4 as 611000, UC4 as 611001 and the locker Coin
(`FieldTrigger_Item_C11_12`) as 611004. The Coin is checked only once the bound room's
compatible slot data says `extra_pickups`; a room that says false drops its evidence ("the locker
Coin is not a check in this room"), and until a room says either way the Coin waits. The rig still
has only Add4 (591001). Steam 1.53.93354, Offline, DLL SHA-256 `becfca4e…a34e9` (5,053,440 bytes),
the same disposable character as above staged fresh for each room (its `archipelago` folder
absent), each room fresh, moved by the same Frida placement from the Entrance Mistle (`teleport 1
0`); Z = census Z + 40,083 (+50 to +120 to stand on the item):

| Room | Step | Result |
|---|---|---|
| A (off) | Loss Shard (S), `FieldTrigger_Item_C12` | `PickupEvidence`, the vanilla award, no check. |
| A | UC4 | "sending check 611001", "confirmed check 611001" 17 ms after the evidence. |
| A | Coin | "the locker Coin is not a check in this room"; no `LocationChecks` names 611004. |
| A | Add4 | `flags=""` (UC4 had set `IAF_BuildUp_EnhanceBc_1`), then "sending check 611000", confirmed 17 ms after the evidence. |
| A | Server | Vein checked exactly [611000, 611001]; Script's receipts were 610000 from 611001 and 610002 from 611000, both found by slot 1. |
| B (on) | Bind, then forward dropped | Bound to slot 1 from the fresh character; "disconnected". |
| B | Coin, offline | "check 611004 queued for reconnect" (the setting was known from this connection, so the check is in the library's log), and its own-world Antique Coin was given once from the cached scout. |
| B | Add4, offline | "check 611000 queued for reconnect". |
| B | Hot reload, forward restored | The reload restored the binding (144 bytes); once the forward was back, "connected", then "confirmed check 611000" and "confirmed check 611004" in the same tick. |
| B | Server | Vein checked exactly [611000, 611004]; receipt 0 was 610003 from 611004, found by slot 1, and the game still had 2 Antique Coins (the vanilla one and the Found one): no second grant. |

UC4 was meant to be B's second offline check. The character died twice to UC4's enemies there
(`PlayerDied`; the first pickup press closed the Mistle tutorial instead), so B used Add4; UC4's
own ID is room A's. Both windows ended with the in-game Quit Game, and the staged saves were
replaced by the originals, whose 184 hashed entries matched.

The portable tests in `tests/ap/delivery_test.cc` cover the rest without the game: an unknown
setting (offline from the start, or slot data the mod can't read) holds only the Coin, never logs
it and doesn't hold back Add4 or UC4; the Coin waits across a hot reload and while another
character of the same room connects, and is sent only once its own character's room enables it;
a Coin taken after its room enabled it is in the log and is sent after a reload; another
generated seed's room turns the character away before Connect, and that seed's own character
reports none of its placements; the rig reports neither UC4 nor the Coin. Before its first save
(`tests/ap/runtime_test.cc`), a new character keeps a placement taken while its slot lookup
failed, but not one taken under an earlier slot or before a slot it refused. Each was red once
against a mutation of the rule it covers, or against the defect it was written for.

Changes made after the Steam run, in review, are shown only by these portable tests: the
cross-seed test, keeping evidence taken while the slot was unknown apart from a slot's own (so a
new character gets only its own), and the slot data reader moved to non-throwing calls. The
ground key match moved into `ap/generated.cc` unchanged. The DLL above predates them.

**Before #111, an unresolved Coin lived only in the host.** Its evidence is host state, kept per
character and kind of room across a hot reload, a disconnect and other characters, but not across
a process exit. The vanilla Coin is taken at the pickup, so a Coin taken while its room's setting
is unknown (offline with no connection this session, or slot data the mod can't read) and not
resolved before the game exits is never reported. Add4, UC4 and a Coin taken after the setting was
known are in the library's check log and survive an exit. #111's pre-interaction guard closes it:
a randomized Coin must not be consumed while its availability is unknown.

## Reward swaps (#108)

**Partial.** Two [generated rooms](../tools/README.md#reward-swaps-108) for testing the
Underground rewards. Each uses a fresh Vein slot 1, data version 2, partner none, no extra
pickups and no Seal. The generator's normal item pool and rules are unchanged. In `swaps`
both slots keep the three item types local. In `foreign` Script (slot 2) plays ChecksFinder.
The fixed delivery rig (#19) and rooms A to D keep their original player settings.

| Room | Generator seed | Seed name | Source in Vein | Expected receipt | Recipient |
|---|---|---|---|---|---|
| swaps | 108009 | 81884490062645558975 | Add4 611000 | Heavy Axe 610001 | Vein |
| swaps | 108009 | 81884490062645558975 | UC4 611001 | Juggernaut Sledgehammer 610002 | Vein |
| swaps | 108009 | 81884490062645558975 | First chest 611002 | Awake MJ018 610000 | Vein |
| swaps | 108009 | 81884490062645558975 | Oliver 611003 | Awake MJ018 610000 | Vein |
| foreign | 123002 | 59010807195084800806 | First chest 611002 | Map Height 80001 | Script |

**Loopback, 2026-12-29.** Archipelago 0.6.8 at the rig pin, packaged world from
`a1e81e1`. Two generations per room gave identical names, slot data and placements. A scripted
Vein client submitted the checks in table order to a fresh MultiServer for each room.
The four local receipts arrived at indices 0 to 3, including the two Awake receipts at
distinct indices. In the other room the ChecksFinder client received Map Height from
slot 1 at index 0. After reconnecting and resending the same locations, the recipient's
full list and the rig's `status` still had exactly those entries. This ordering follows the
test actions. In a player run compare each receipt to its source in actual pickup order.

**Tracker replay.** Fed the slot 1 `Connected` snapshots and `RoomUpdate` checks from
those server transcripts through the [callback harness](../poptracker/tests/callbacks.lua)
with Lua 5.4 and the pack ZIP from `a1e81e1`. Both variants matched every check and the
reconnect snapshots. Four of four rows were DONE for `swaps`, only the chest for `foreign`.
The disabled Coin stayed inactive. This tests the packaged scripts with a simulated
PopTracker interface. The desktop application did not connect during either run.

**Steam, local swaps (2026-12-29).** One fresh copy of the unbound T save, with the
`swaps` server above. Steam Offline, connected as Vein (slot 1), no prior checks or
receipts. The development build was `a1e81e1` plus two temporary approach points
(DLL SHA-256 prefix `e0595e80`). After `teleport 1 0`, a guarded move to Add4 at the
actor position plus 87 Z landed at (-14327.5, -3372.8, 38370.1). A Lost stayed down
the corridor. No combat. The second move used `goto heavy-axe-chest`. Both targets
read untouched before and after positioning. One press of E at each prompt.

| Source | Vein checked after the press | New receipt for Vein | Carried Heavy Axe / Awake MJ018 | Native row |
|---|---|---|---|---|
| Pick Up at Add4 | 611000 | 0 · 610001 from 611000 | 0 / 0 to 1 / 0 | Heavy Axe × 1 |
| Open at the first chest | 611000, 611002 | 1 · 610000 from 611002 | 1 / 0 to 1 / 1 | Awake MJ018 × 1 |

Both awards were withheld and both checks confirmed. Neither item entered storage.
The Sledgehammer stayed at zero carried and stored. `WAF_Hammer_B` rose on Add4 and
`IAF_BuildUp_EnhanceBc_1` was still false after it. The chest read opened. The swapped
order matters. In [the earlier Add4 control](#generated-rooms) the vanilla Awake came
with the check. Here the Awake count rose only at the chest, which gave no second axe.
Each capture showed the expected row once, with no original reward row. The first
receipt logged "received 1 items while away" even though the client was connected.

After exit the server ledger contained just 611000 and 611002 with the same two
receipts at indices 0 and 1. The one `task game-test` reload passed 15 of 16 suites.
Performance failed on the 57.1 ms first tick against 50 ms (#89).
Replaying slot 1's snapshots and updates from this run through both pack variants
left only Add4 and the chest DONE, including on
reconnect. The disabled Coin stayed inactive. The server saw the two checks again
after the reload with no second item send. The restore matched all 190 manifest entries.

**Still to check.** We did not read `IAF_BuildUp_EnhanceBc_1` after opening the chest.
On a fresh run, read it just after that first Awake, before another receipt.
In this local room, take UC4 and beat Oliver. Confirm that UC4 gives
only the Sledgehammer and that Oliver gives the second Awake, with a distinct index,
the goal and no vanilla hammer. Keep the scripted Berserker Core separate. Check
cancellation, re-entry, cold Continue and PopTracker itself. Keep these assisted checks
separate from the small manual playthrough and the full demo (#125).

**Steam, ChecksFinder (2026-12-29).** Fresh T clone, Steam Offline, development
build `6d22d65` (DLL SHA-256 prefix `337711e7`), connected as Vein in `foreign`.
Both slots started empty. The first chest withheld its native reward and confirmed
611002. Script received Map Height at index 0. Vein's inventory did not change.
The capture showed "Map Height for Script" and no native item row.

A scripted ChecksFinder player then sent four items to Vein. Each receipt came from
slot 2. Counts below are carried items.

| Index | Script check | Item | Observation on Steam |
|---|---|---|---|
| 0 | 81013 | Heavy Axe | 0 to 1 while connected, one native row despite the "while away" log |
| 1 | 81000 | Juggernaut Sledgehammer | 0 to 1 on reconnect |
| 2 | 81015 | Awake MJ018 | 0 to 1 on the same reconnect, both rows visible together |
| 3 | 81018 | Awake MJ018 | Still 1 while the menu was open, then 2 with one row after closing it |

Storage stayed at zero for both weapons, Awake and the Coin. The journal recorded
`WAF_Hammer_B` on receipt 0, then `WAF_Hammer_A_Col2` and `IAF_BuildUp_EnhanceBc_1`
on reconnect. These flags each changed from false to true.

Only the forward was down for the two delayed checks. Neither item arrived in the
game before reconnect. The disabled Coin still gave one Antique Coin with its native
row. The ledger after the one `task game-test` reload still showed only 611002 for
Vein and the same receipt lists for both slots. Fifteen suites passed. Performance
failed on the 53.4 ms first tick against 50 ms (#89). Replaying Vein's snapshots and
updates through the two tracker variants again marked only the chest DONE. This
replay excluded checks in Script's world and did not run the desktop application.

## Underground rehearsal (#125)

**Prepared, not played.** This section is the route, room and expectations for one rehearsal
of #125. It covers the five release checks, the goal notice (#116), the Offline guards (#117),
the solo partner (#118) and the Oliver Seal gate (#121). The loopback run below replaced the
game with a scripted Vein client. It shows what the server will hold, not what the mod does.

### Room

Two Code Vein slots from the apworld packaged at `e1935b4` (`apworld/package.py`, default
`--mtime`; SHA-256 `0ffe288f…895ee3`). The generator seed is 125004, the seed name
`05563119495299411201`, and the spoiler is level 2. Vein (slot 1) has `extra_pickups: true`,
`oliver_seal: true` and `partner: none`. Script (slot 2) has the template's options with
`extra_pickups` and `oliver_seal` off. Script stays a scripted Code Vein client. Serve with
`!collect` enabled and `!release` off, as for the generated rooms, on a fresh server each time.
`ap_generated_room.py` generates and serves it as room `seal`, checking every placement below
first ([tools/README.md](../tools/README.md#seal-rehearsal-125)).

| Source | Vanilla award (withheld) | AP item | Recipient |
|---|---|---|---|
| Vein, first chest 611002 | Heavy Axe | Awake MJ018 | Vein |
| Vein, Coin 611004 | Antique Coin | Juggernaut Sledgehammer | Vein |
| Vein, Add4 611000 | Awake MJ018 | Awake MJ018 | Script |
| Vein, UC4 611001 | Awake MJ018 | Juggernaut Sledgehammer | Script |
| Vein, Oliver 611003 | Juggernaut Sledgehammer | Antique Coin | Vein |
| Script 611001 | — | Heavy Axe | Vein |
| Script 611002 | — | Seal: Oliver Collins | Vein |

Seed 125004 is the first seed from 125001 that puts Vein's Seal in Script's world, so the
operator decides when it arrives. It also meets the other conditions. No Vein check gives Vein
its own vanilla award, so a suppression failure shows up. Vein has both local and outbound
checks, and Script sends one ordinary item. Two generations gave the same seed name, slot data and
placements. Script's other two locations (611000 and 611003) stay unchecked.

### Route

The character is new, made at character creation. The cfg names slot Vein, the title choice is
Offline, and the save and tracker are disposable. The player walks and fights normally. There
is no `teleport`, `goto`, Frida placement, console command or log access. The order below comes
from the catalog's descriptions and earlier approach evidence. Nobody has walked it as one
route: the first chest is reached from the Entrance Mistle through a lit passage and past a
pair of Lost, and the Coin stands in the locker row beside the passage that ends at Add4. The
expectations are tied to each source, not to the order. If the tester picks things up in
another order, Vein's own receipts take their indices in that order.

| Step | Player action | Operator | Expected on the server | Expected in the game |
|---|---|---|---|---|
| 0 | Prologue to the Underground Entrance | Server up, both slots fresh | Vein bound; nothing checked | No AP item in the prologue; no Online warning (#117); Oliver walks with the player (#118: the mod changes nothing) |
| 1 | Open the first chest | — | 611002 checked; Vein index 0 Awake MJ018 | One Awake row, no Heavy Axe |
| 2 | Pick up the Coin (connected) | — | 611004; index 1 Sledgehammer | One Sledgehammer row, no Antique Coin |
| R1 | — | Drop the forward after step 2 | Vein disconnected | The disconnected state, with nothing lost |
| 3 | Pick up Add4 while disconnected | Script checks its 611001 | Script 611001 checked; Vein index 2 Heavy Axe | Add4 queued; no Awake from Add4 |
| R2 | Rest at the next Mistle | Restore the forward | Reconnect replays 0–2; 611000 confirmed; Script index 0 Awake | Heavy Axe once, as received while away; one outbound Awake for Script; no second Awake or Sledgehammer |
| 4 | Pick up UC4 | — | 611001; Script index 1 Sledgehammer | One outbound notice; no Awake |
| 5 | Walk into Oliver's arena | — | Nothing | Denied, one centered Seal warning per push; back away and push again for a second warning (#121) |
| 6 | Wait outside the arena | Script checks its 611002 | Vein index 3 Seal | The gate opens with no warning; no inventory row for the Seal |
| 7 | Enter, fight, defeat Oliver | — | 611003; index 4 Antique Coin; one `Goal` broadcast for Vein | Louis joins at the intro (`e01700`); no Sledgehammer; one Antique Coin row; one completion notice once the HUD is ready (#116); Berserker Core from its own story sequence, separately |
| 8 | Continue to Home Base, then Quit Game | Keep the room running | Unchanged | — |
| 9 | Cold start, Offline Continue, travel back to the Underground | — | Replay 0–4; no new checks, receipts or `Goal` | Nothing given; taken pickups absent and chests open; no second completion notice; a returning partner set aside with its notice (#118, after `e02100`) |

Take the Coin while connected. If the room's extra pickup setting is unknown, #111 refuses
the pickup. Wait for the setting and try again. The [host-only loss](#generated-rooms)
predates that guard. After play, compare
the server, tracker and inventory once. The expected final server state matches the loopback
run below. Vein has checked all five, with receipts 0 Awake (611002, slot 1), 1 Sledgehammer
(611004, 1), 2 Heavy Axe (611001, 2), 3 Seal (611002, 2) and 4 Antique Coin (611003, 1). Script
has checked 611001 and 611002, with receipts 0 Awake (611000, 1) and 1 Sledgehammer (611001, 1).
Awake counts don't settle the comparison: vanilla Add1–Add3 stay Awake pickups outside the
catalog. Count rows and receipts instead. Note the starting class's weapons at the first Mistle.

Each case runs once. When a step fails, record it as failed and stop before the next step that
needs it. Don't retry in the same window and don't route around it. `!collect` never opens the
gate (#121), and no assisted move replaces a walk.

### Steam readiness

**Prepared offline, 2026-12-31; not played.** This is the natural route from a new character to
Oliver on Steam. It uses no `teleport`, `goto`, Frida or console command. Logs are read only
after a step, never to steer.

*   **Before play.** Back up and hash every save and keep Steam Cloud off. Put an empty save set
    in place so the title starts a new game, and stage `archipelago.cfg` with `slot=Vein` and no
    `checks=` line. Deploy one pinned build and record its DLL SHA-256. Run `rehearse` once on
    the same apworld, then `serve --room seal` on a fresh server. At the title, park the cursor
    outside the menu and pick Offline. A hover can select Online. Name the character with
    virtual-key input.
*   **Prologue.** It is the Opening up to `e01300`. Items wait there. Oliver becomes the partner
    after `e01300` (story-order.md), and `partner: none` keeps him. Its length has not been
    measured.
*   **Route risks, from earlier windows.** All of these are combat or navigation:
    *   The pair of Lost before the first chest took a starting-weapon character from 845 HP to
        0 in two exchanges (#113).
    *   An unseen Lost near (-24450, -5100) on the west ramp killed a character in seconds (#134).
    *   An enemy near UC4 killed a character twice (#109, #111).
    *   Walking straight from Mistle 2 dead-ends among the wrecks.
    *   Oliver has never been beaten without the #115 assist.

    A death costs only Haze and respawns at the last Mistle. That doesn't break the route, but
    each source's index then follows the actual pickup order, as the table above allows.
*   **Feasibility of automation.** Driving this route with automated input is not feasible.
    Held keys do not replay deterministically, and steering needed a `position` readout, which
    is a development command. On-foot combat against the Lost failed every time it was
    automated. A boss win would also need the assist. The menus, the title's Offline choice and
    naming can be driven from screenshots. The operator side is scripted: Script's two checks,
    the forward drop for R1 and R2, and `status`. The walking and the fight need a human player
    at the keyboard.
*   **Blockers before a player run.** #125's playtest needs native connection controls and a
    shared acquisition queue (scope.md, "Player-facing prologue demo"). The connection menus
    are still partial (#97, #99), so R1 stays an operator's network drop and the cfg sets the
    slot. Only the west approach to the gate has evidence (#121). The Coin must be taken while
    connected (#111). The first tick is over its budget (#89), but that is not a route blocker.
    With a pinned build and a human player, the route above can be run as an assisted rehearsal.
    It is not the invited playtest.

### Gate gaps

The Seal is off by default. Turning it on here is deliberate, so that #121 gets its route.
These cases stay open after this route unless they happen in it:

*   Only the west approach has evidence. If the player gets in another way without the Seal,
    that's a #121 defect. Record the approach, as #119 asks.
*   A death without the Seal, a cold Continue without the Seal, and a retry after a loss with
    the Seal (Louis stays away then, per [story-order.md](story-order.md)) are covered only if
    they happen. Don't force them.
*   If the gate stays shut after the Seal arrives, Oliver is out of reach. Record it as a
    failure. No fallback exists in this route.
*   The goal notice depends on the server's broadcast. A missed broadcast or a late or
    disconnected delivery isn't forced here (#116).
*   No Online load is made, so #117's configured warning stays unobserved.
*   The status display is a passive preview, and there is no in-game disconnect, endpoint change
    or connection editing (#99). R1 is a network drop by the operator, not a player control.
*   The other 29 placements in #124's catalog stay vanilla, and the release catalog has five.
*   The PopTracker desktop app didn't connect to this room.

### Loopback run

**Loopback, 2026-12-31.** Archipelago 0.6.8 at the rig pin on Linux, Python 3.13.18, pure
Python location store, a fresh MultiServer on loopback. A scripted Vein (mask 7) stood in for
the game and Script was scripted. The script sent checks in the route's order. It closed Vein's
socket for R1 and R2, resent Vein's whole log on reconnect, and closed it again for the cold
Continue.

| Step | Server |
|---|---|
| 1, 2 | Vein receipts 0 Awake and 1 Sledgehammer, each with its `RoomUpdate` |
| 3, disconnected | Script's 611001 checked; nothing sent to Vein yet |
| R2 | `Connected` listed 611002 and 611004 as checked; `ReceivedItems` from index 0 gave 0 Awake, 1 Sledgehammer and 2 Heavy Axe (from slot 2). The resent log added only 611000, and Script got index 0 Awake. |
| 4 | 611001; Script index 1 Sledgehammer |
| 6 | Vein index 3 Seal, found by slot 2 |
| 7 | 611003 alone gave index 4 Antique Coin and no `Goal`. `StatusUpdate` 30 gave one `Goal` broadcast: "Vein (Team #1) has completed their goal." |
| 9 | `Connected` showed all five checked and none missing. The replay was 0–4 unchanged. Resending all five checks and `StatusUpdate` 30 added no `RoomUpdate`, receipt or second `Goal`. |

The final `Sync` for each slot matched the expected state above. A second run on a fresh
server gave the same transcript. Each run took 33 s, mostly the script's quiet-period waits.
This confirms the server side of steps 1–9. Whether the mod produces those packets from a
player's actions, with the feedback in the game column, is what the route itself must show.

**Repeatable, 2026-12-31.** The script above is now `ap_generated_room.py rehearse`. It plays
the same steps against a fresh `seal` room and fails unless both slots' final checks and receipts
match the expected state above starting at receipt index zero. Exactly one `Goal` must match
Vein's connected team and slot. Script stays connected across both reconnects. Its count
includes broadcasts read while waiting for check acknowledgements, even in the same frame.
Early broadcasts ahead of the chest, Add4 and Oliver replies each failed the regression
test before the count was retained. A replay on reconnect must not broadcast a second one.
A rejected command fails the rehearsal even during that quiet period. Tests caught a rejected
replay, index seven in place of zero, a different team and a different slot. A fresh loopback
run passed after these checks were added.

The apworld was the same `0ffe288f…895ee3` package, since
`apworld/` is unchanged since `e1935b4`. Two runs on loopback passed with seed name
`05563119495299411201`. Each took 13 to 14 s and printed the same output apart from its run
folder. Each server transcript had one goal notice.

### Data version 3 loopback (#124)

**Scripted, 2026-12-31; not played.** `ap_generated_room.py underground` runs #124's catalog
in all four option states, `v3` to `v3-seal-coin`, with two Code Vein slots and the room's
options for both ([tools/README.md](../tools/README.md#data-version-3-rooms-124-125)). Both
packages came from #124's catalog commit `47e7e2b`, which makes data version 3 the default
package and moves the five-check fixture behind `package.py --preview`. With the default
`--mtime`, the version 3 package was `af09ff91…7c3b67` and the preview package
`5ccc418e…d60b`. Archipelago 0.6.8 at the rig pin on Linux, Python 3.13.18, one fresh loopback
MultiServer per room.

| Room | Seed name | Checks per slot | Seal receipt (index, source, step) | Gated checks at steps |
|---|---|---|---|---|
| `v3` | `25866990577149128796` | 33 | — | — |
| `v3-coin` | `47965881092829612368` | 34 | — | — |
| `v3-seal` | `93518446968931759662` | 33 | Vein 30, Script's 611033, 62; Script 20, Vein's 611024, 44 | Vein 63–65; Script 45, 51, 55 |
| `v3-seal-coin` | `61991453481674102540` | 34 | Vein 22, Script's 611024, 49; Script 24, its own 611023, 45 | Vein 50, 52, 56; Script 47, 53, 57 |

In every room each slot's slot data had `data_version` 3 and both features as set. Each slot
had exactly one Seal with the Seal on and none with it off. Neither Seal was behind its own
slot's gate. All 66 or 68 checks were acknowledged, both slots kept theirs across the reconnect
at Vein's halfway point, and every receipt matched its placement at the next index. Oliver's
check left both slots below Goal. Each slot reached `ClientStatus` 30 only with its own
`StatusUpdate`, and the other slot stayed below it until then. Each transcript has one goal
notice per slot. Vein's cold Continue replay changed nothing. Each slot's final `Sync` from
index 0 matched the placements in check order. One run on the committed packages took 38 s for
all four rooms. Four earlier runs on uncommitted packages with the same bytes gave the same seed
names and Seal lines. `rehearse` on the committed preview package still matched seed 125004's
placements and ledgers, with seed name `05563119495299411201`, in 13 s. Each command refused the
other version's package before generating.

**Limits.** These are server-side results with scripted clients. No game, mod build,
PopTracker or human player took part. The order is the script's: lowest unchecked location
first, alternating slots. It is not a walkable route, and the exit-side gating of 611026 and
611028 is the apworld's rule, which is not yet verified in the world. The v3 seeds were not
selected for any placement; they only had to fill. The mod did not join these
rooms. #125's natural playtest, every in-game column of the route above and
all of #125's manual cases remain untested.

### Focused Underground trial (#124)

`task underground-trial` uses the same generator as the other rooms. Use `plan` for
the future game evidence sheet or `rehearse` for a fresh loopback server. Seed 140114
(`33583080539547898152`) has Coin and Seal off and no partner. The packaged world
from `9f128de` reproduced all 66 placements and the same spoiler as the original
search. The two multidata files differed in bytes but decoded to equal data.
Pin the actual file used for any trial.

The scripted rehearsal passed. Vein checked C, C5, R3, UC5, UC7 and the Blue Hounds
chest. Script received six items and Vein received none. Script then checked 611012,
611014 and 611003. Vein received Regen Inducer ×5, Map of the Den of the Dead and
Blue Hounds at indices 0, 1 and 2. Both final ledgers matched.

This tests server behavior only. In the game, check the map is absent before and
after UC5 until receipt 1. Check that UC7 gives Vein no Vivifier even though Script
receives one. Use the sheet to verify withholding, persistent flags and inventory
changes separately. The scripted order makes no claim about a walkable route.

### Steam Underground attempt

On Steam 1.53.93354, development build `16bdfc6a`, a fresh Offline character
entered room 140114 on a persistent local server. Declining the first offer
disconnected the client. Both players still had empty ledgers. The second offer
showed the same seed, slot Vein and zero checks to merge. Accepting it bound
slot 1 once. Reopening Stats showed the expected identity. The tutorial Mistle
was available before talking to Cruz. Resting there produced a second slot 0
snapshot and changed the character file hash. Both ledgers were still empty.

This attempt planned seven checks, with Oliver after the chest and before UC7
and UC5. At the Underground entrance all seven vanilla articles had zero carried
and stored, including the hammer and map. The character fell from a broken
walkway before the first target. The journal recorded death and another snapshot.
The server still showed no checks or receipts for either player. The attempt
ended there. Withholding, deliveries, Goal and the route remain unverified.

### Targeted Steam checks

On 2027-01-01, Steam 1.53.93354, game Offline, development `3e2a393`.
A [separate consent trial](connection-ui.md#settings-follow-up-on-steam)
checked the revised prompt. For the six checks, a disposable build added
only development positioning targets for the five ground actors and the
veil chest. It used an already bound fixture and a fresh server for 140114.
The order below follows this run, independent of the scripted order.

| Actor | Check | Script receipt index | Item |
|---|---|---|---|
| C | 611008 | 0 | 610007 |
| C5 | 611018 | 1 | 610018 |
| R3 | 611023 | 2 | 610008 |
| BP_ItemBox4_2171 | 611030 | 3 | 610023 |
| UC7 | 611028 | 4 | 610017 |
| UC5 on St02_St05_GameBP | 611026 | 5 | 610009 |

Each named award was withheld and each check confirmed once. The six vanilla
counts stayed unchanged through the checkpoint. Vein had no receipts and no
map. Script then checked 611012, 611014 and 611003. Vein received Regen
Inducer ×5 (three carried, two stored), Map: Den of the Dead and Blue Hounds
at indices 0, 1 and 2. The map flag became true. Counts held through rest,
a development death and respawn, hot reload and cold Continue. The chest
remained open. The server still had six Vein checks and three receipts.
The [Seal and Goal trial](bosses.md#seal-room-on-steam) used a different room.

Near the arena `task game-test` passed 16/16 including reload with the
expanded catalog. This does not certify every timing sample. In the pickup
window one of 11 ground input calls exceeded 10 µs (worst 13.8 µs). Eight
queue steps exceeded 2 ms (longest 13.2 ms loading the character binding).
Cold startup reached 4.8 ms for character save hooks. The suite interval
itself included a 10.4 µs simulated refusal and a 3.8 ms save hooks step.
Natural traversal, map use with Davis and an uninterrupted playtest remain open.

### Recording a consent trial

Start a fresh server and a new disposable Offline character with an empty check log.
Keep the server state between creation, cancellation and retry. Use a development
build with the pickup journal and start a fresh log before character creation.
A release log omits evidence needed for this test.

1.  Wait for the first normal save and verified unbound identity. Validate the room
    and inspect the full seed and slot name. Cancel. Check that both players still
    have zero checks and receipts. Independently check the local unbound log and
    inventory. A quiet server cannot prove that the character kept its pickups.
2.  Retry on the same character. Verify a fresh offer for Vein with no offline
    checks to merge. Record the confirmation and its time manually, excluding
    credentials. A snapshot line alone cannot prove a binding or a player's Yes.
3.  Record the six initial inventory counts. Check all six targets before Script
    delivers anything. Record the checkpoint counts immediately. The bundle, map
    and veil are also vanilla awards on this route, so final counts alone could
    hide a leak. Compare the server ledgers with the rehearsal at the checkpoint.
4.  Give each Script delivery its own step. Confirm its receipt and inventory
    change in game before sending the next. Record final counts and both ledgers.
    Check the recorded log and counts with [trial-evidence](../tools/README.md#focused-underground-trial-evidence).
    The checker rejects a journaled unload, load or new game between first save
    verification and the final delivery. Keep manual confirmation and the independent
    server records with the result.

The prompt and input path still need live integration. This procedure describes
the evidence to collect once that work is ready.
