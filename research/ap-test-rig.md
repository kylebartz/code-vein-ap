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

This probe used two Python clients. The generated world and tracker comparison is in
issue #79. Issue #95 covers in-game suppression and preserving independent story events.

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
