# Archipelago client core: design input

> **Superseded.** This is the research that led to game-mod-libs' Archipelago library. The
> library's `archipelago/SPEC.md` is what was decided, and differs from this in places: notably,
> received items are tracked as an applied count plus a list of held items, not by strict order
> (conclusion 1 below), and own-world items are granted at pickup. Where they disagree, the
> specification wins.

Design input for a shared C++ "AP client core" used by every in-game Archipelago mod (Code Vein
first). Researched 2026-12-21 from primary sources. Code references are permalinks to the
commits read:

| Source | Commit read | Notes |
| --- | --- | --- |
| [ArchipelagoMW/Archipelago][ap] | `9694ed35` (main, 2026-12-20, `__version__` 0.6.9) | latest release is 0.6.8 (2026-10-04) |
| [black-sliver/apclientpp][apcpp] | `6b28cc17` (2026-10-10) | C++, header-only |
| [black-sliver/wswrap][wswrap] | `2fe4b74a` (2026-11-30) | apclientpp's socket layer |
| [fswap/from-software-archipelago-clients][fsw] | `080e2120` (2026-05-09) | Rust, DS3 + Sekiro; pins archipelago_rs 2.1.1 |
| [ryanisaacg/archipelago_rs][aprs] | `3bc78ace` (v3.0.1, 2026-11-30) | Rust |
| [ArchipelagoMW/Archipelago.MultiClient.Net][mcn] | `0c57591d` (2026-03-21) | C# |
| [machinezone/IXWebSocket][ixws] | `270cd209` (2026-11-26) | C++ WebSocket candidate |

Conventions: **MUST** means the spec, the "adding games" hard requirements or the server code
forces it. **Recommend** is this document's opinion. *Uncertain* marks claims that need testing.

---

## 0. Key conclusions

1.  **The server is the source of truth for items. The game save is the source of truth for
    "how many of them this save has applied".** Persist one integer, `applied_count` (the
    ReceivedItems index already granted), **inside the game save** (or in a sidecar written in
    the same save hook), bound to `seed_name` + slot name + `items_handling`. Everything else
    (resync, duplicates, reloading an older save, server restarts) follows from that. Getting this
    wrong is the most common real bug: [fswap#34] ("All items re-granted on every reconnect").
2.  **Use `items_handling = 0b111` (full remote) for runtime-replacement mods.** Every item,
    including your own world's and starting inventory, then arrives through the one indexed
    list. The mod never grants an item at pickup time; it only sends `LocationChecks`. This also
    makes "reload an older save" correct for own-world items. Section 2.1 gives the trade-off.
3.  **Never deduplicate items by value.** Identical `(item, location, player)` triples are
    legitimate (`/send_multiple`, start inventory, `!getitem`). The index is the only identity.
    MultiClient.Net shipped this bug ([mcn#46]).
4.  **Locations: keep an append-only journal per (seed, slot) and resend the whole set on every
    `Connected`.** `LocationChecks` is idempotent by spec. Never send checks for a save bound to a
    different seed.
5.  **Goal: re-send `StatusUpdate{30}` on every `Connected` once reached.** apclientpp silently
    drops a StatusUpdate made while disconnected (it stores it and never sends it), so don't rely
    on the library.
6.  **Networking: run socket I/O on a dedicated thread; grant items only on the game thread.** The
    server pings every 20 s and drops clients that stall (websockets defaults; [mcn#150] shows
    a stalled reader getting dropped). UE loading screens can block the game thread longer than
    that.
7.  **Transport recommendation: IXWebSocket + mbedTLS 3 + zlib** (BSD-3 / Apache-2.0 / zlib, all
    plain CMake). It does wss with the Windows root store and permessage-deflate without OpenSSL or
    the websocketpp/asio version trap. WinHTTP's WebSocket API is the zero-dependency fallback,
    but it cannot do permessage-deflate. The spec calls uncompressed connections deprecated, and an
    open server PR ([ap#5352]) would refuse `GetDataPackage` to uncompressed clients.
8.  **ws vs wss:** archipelago.gg is wss-only (since Jan 2023, [apcpp#9]); local servers are
    plain ws by default. With no scheme given, try `wss://` then `ws://`, and remember which one
    worked for the host.

---

## 1. The protocol as a client must implement it

Primary source: [docs/network protocol.md][spec]. Server behaviour is from
[MultiServer.py][ms] where the spec is silent. Every frame is a JSON **array** of command
objects (`{"cmd": ...}`). Several commands can share a frame, and order within a frame is
significant.

### 1.1 Handshake ([spec § handshake][spec-hs])

```text
socket open ─▶ RoomInfo ─▶ (GetDataPackage ─▶ DataPackage)? ─▶ Connect ─▶ Connected | ConnectionRefused
                                                                    └▶ [ReceivedItems index=0] (same frame as Connected, only if non-empty)
                                                                    └▶ PrintJSON Join (broadcast)
```

*   After `ConnectionRefused` the server **keeps the socket open** and accepts another `Connect`
    ([spec][spec-hs]). Re-`Connect` on an authenticated socket is also allowed; it re-auths and can
    switch slot ([ms L1990-1995][ms-connect]).
*   Server-side, `Connect` is processed as
    ([ms L1955-2033][ms-connect]): password → slot name (`InvalidSlot`) → game name (`InvalidGame`,
    skipped for `Tracker`/`TextOnly`/`HintGame` tags with empty game) → version against
    `max(MultiServer.min_client_version = 0.5.0, world.required_client_version)`
    (`IncompatibleVersion`) → `items_handling` parse (`InvalidItemsHandling`). With
    `--compatibility 0`, an exact version match is required.
*   The reply is `[Connected, ReceivedItems{index:0, items: start_inventory + items}]` **in one
    frame**, and the ReceivedItems part is **omitted if the list is empty** ([ms
    L2014-2019][ms-connect]). Do not wait for a ReceivedItems after connecting.

### 1.2 Client → server packets

| Packet | What a game client sends / must know |
| --- | --- |
| **Connect** | `password` (str/null), `game` (exact apworld game name), `name` (**original slot name**, not alias), `uuid` (str; reference clients persist one in `%LocalAppData%/Archipelago/Cache/common.json` ([Utils.get_unique_identifier][ap-uuid]); it is only recorded by the server), `version` = `{"major","minor","build","class":"Version"}`. **The `class` key is required** ([spec § NetworkVersion][spec]). Also `items_handling` (int flags, below), `tags` (list), `slot_data` (bool; default true server-side). |
| **ConnectUpdate** | Only `tags` and `items_handling`. Changing `items_handling` makes the server **reset and resend the whole list with index 0** ([ms L2036-2052][ms-cu]). Use it to toggle `DeathLink` when slot_data says so. |
| **Sync** | No args. Server replies `ReceivedItems{index:0, full list}`. **If the list is empty, it sends nothing** ([ms L2069-2075][ms-sync]). |
| **LocationChecks** | `locations: [int]`. Idempotent: "duplicates do not cause issues". The server ignores IDs not in this slot's multidata ([ms L1219-1225][ms-rlc]). New checks trigger `ReceivedItems` to recipients, `PrintJSON ItemSend` to the team, and `RoomUpdate{checked_locations: new only, hint_points}` to the sender's slot. Rejected (InvalidPacket) for Tracker/TextOnly/HintGame tags. |
| **LocationScouts** | `locations`, `create_as_hint` (0 = silent, 1 = hint all, 2 = only broadcast new). Answered by **LocationInfo**, in which `NetworkItem.player` is the **receiving** player (the reverse of everywhere else). Hint 1/2 creates *persistent* hints even for found locations, so filter client-side. |
| **CreateHints / UpdateHint** | Newer (2025). Hint own locations / set a `HintStatus` (cannot set `FOUND`=40). |
| **StatusUpdate** | `status` int: `CLIENT_GOAL = 30`. Goal **cannot be undone**; repeats are harmless ([ms L2321-2335][ms-status]). It may trigger auto-release/collect depending on room permissions. |
| **Say** | `text`: printable, at most `max_say_length` chars. Messages starting with `!` are server commands (`!hint`, `!release`, `!collect`, `!remaining`, `!getitem`, ...). |
| **GetDataPackage** | `games: [str]` is **required since 0.6.8**: no games means an empty reply ([commit 476b0a65][ap-dp068]). Needs no auth. |
| **Bounce** | `games/slots/tags/teams`, `operator` (`legacy` default = `teams and (games or slots or tags)`), `data`. Delivered to **every matching endpoint, sender included** ([ms ~L2266][ms-bounce]). |
| **Get / Set / SetNotify** | Data storage. Get → `Retrieved` (extra args echoed back). Set: `key`, `default`, `want_reply`, `operations` (replace/default/add/mul/.../update). SetNotify → future `SetReply`s. Special read-only keys use the `_read_` prefix: `_read_hints_{team}_{slot}`, `_read_slot_data_{slot}`, `_read_client_status_{team}_{slot}`, `_read_race_mode`, `_read_item_name_groups_{game}`, ... |

`items_handling` flags ([spec][spec]; server semantics [ms L1211-1216][ms-sit] and
[L257-267][ms-ih]):

| Bit | Meaning | Server effect |
| --- | --- | --- |
| 0b001 | receive items from other worlds | otherwise `no_items`: no ReceivedItems ever |
| 0b010 | also items from your own world | selects the server's `remote_items=True` list |
| 0b100 | also starting inventory | prepends `start_inventory` (items with `location=-2, player=0`) |

The server keeps **two separate append-only lists per slot** (own-world items included or not)
and prepends start inventory per connection. **The `index` you receive is an index into the list
your flags select.** An `applied_count` persisted under one `items_handling` is meaningless
under another, so persist the flags with the count.

### 1.3 Server → client packets

| Packet | Semantics that matter |
| --- | --- |
| **RoomInfo** | Sent on socket open. `version`, `generator_version`, `tags`, `password` (bool), `permissions` {release, collect, remaining → Permission int}, `hint_cost`, `location_check_points`, `games`, `datapackage_checksums` {game: checksum}, **`seed_name`**, `time`. **Check `seed_name` against the save here, before sending Connect.** |
| **ConnectionRefused** | `errors` ⊆ {InvalidSlot, InvalidGame, IncompatibleVersion, InvalidPassword, InvalidItemsHandling}. Only InvalidPassword is recoverable without user config changes. |
| **Connected** | `team`, `slot`, `players` [NetworkPlayer], `missing_locations`, `checked_locations`, `slot_data` (if requested), `slot_info` {"slot as string": NetworkSlot{name, game, type, group_members}}, `hint_points`. JSON object keys are strings: convert to int. Slot 0 is "Archipelago" (the server). |
| **ReceivedItems** | `index` = position of `items[0]` in the slot's list; `items` [NetworkItem]. Rules: index 0 → **this is the complete list; replace the session list**. index == expected → append. index ≠ expected → send `Sync` (+ `LocationChecks` with all known checks) ([spec § Synchronizing Items][spec-sync]). |
| **LocationInfo** | Reply to scouts. `player` = receiver. |
| **RoomUpdate** | Any RoomInfo/Connected field, changed fields only. `checked_locations` is **partial**: new checks only, including checks made by a co-op partner on the same slot, by `!release`, or by `/send_location`. `players` is always complete (alias renames). `missing_locations` is never sent. |
| **PrintJSON** | Display `data` [JSONMessagePart]; `type` optional/unknown → still display. Parts: `text`, `player_id` (resolve to alias), `player_name`, `item_id` (resolve **in the owning player's game** via `player`), `item_name`, `location_id` (resolve in `player`'s game), `location_name`, `entrance_name`, `hint_status`, `color`. Item flags on parts: 1 progression, 2 useful, 4 trap. Extra fields by type: `receiving`, `item`, `found`, `team`, `slot`, `message`, `tags`, `countdown`. |
| **DataPackage** | `data.games[game] = {item_name_to_id, location_name_to_id, checksum}`. IDs are only unique per game. |
| **Bounced** | Echo of a Bounce; DeathLink when `"DeathLink" in tags`. |
| **InvalidPacket** | `type` (cmd/arguments), `original_cmd`, `text`. Log it; it usually means a client bug. |
| **Retrieved / SetReply** | Data storage replies; extra args are echoed (use them as request ids). |

**NetworkItem** = `{item, location, player, flags}`. In ReceivedItems, `player` is the **finder**
(the world the item was in). Special values: `player 0` = server; `location -1` = cheat/admin
(`!getitem` gives `player = your own slot` ([ms L1760][ms-getitem]); admin `/send` gives
`player 0` ([ms L2500][ms-send])); `location -2` = starting inventory ([ms L590][ms-si]). IDs
are in ±(2^53−1): use `int64_t`. IDs ≤ 0 are reserved for AP.

### 1.4 Data package and caching

*   Compare `RoomInfo.datapackage_checksums[game]` with the cached checksum. Request
    `GetDataPackage{games: [stale ones]}` only. Store per game per checksum.
*   **Recommend: use the shared AP cache** so our mods, CommonClient, PopTracker and apclientpp
    interoperate:
    `platformdirs.user_cache_dir("Archipelago")/datapackage/<file-safe game>/<checksum>.json`, which
    is `%LocalAppData%\Archipelago\Cache\...` on Windows ([Utils L379-391][ap-dpcache]; the
    apclientpp README says the same). Writes must be atomic (temp + rename). Treat a corrupt file as
    a cache miss.
*   Packages can be large: [mcn#150] reports 600-800 KB for one room. Parse JSON on the network
    thread, never on the game thread.
*   A world without a checksum ("custom data package") means "always fetch" (CommonClient
    [L682-689][cc-dp]).
*   **Recommend:** our own game's name↔ID tables are compiled into the mod from the apworld
    (the mod needs them to place items anyway). The data package is only needed to *display*
    other games' names. A missing name degrades to `"Unknown item (ID n)"`; never crash.

### 1.5 DeathLink ([spec § DeathLink][spec])

Bounce
`{tags:["DeathLink"], data:{time: unix float, cause: str (should contain player name),
source: slot name}}`.
Participate by adding tag `DeathLink` (in Connect or via ConnectUpdate). Because Bounce echoes to
the sender, **every client receives its own deaths**. CommonClient filters by
`data.time == last_death_link` ([CommonClient L1124-1131][cc-bounced]).

### 1.6 Hints

The current hint list is `Get` + `SetNotify` on `_read_hints_{team}_{slot}`, which is what
CommonClient does on Connected ([L1049-1063][cc-connected]). The value is `[Hint]` =
`{receiving_player, finding_player, location, item, found, entrance, item_flags, status}`. The
UI lists hints where we are the receiver (what to look for) or the finder (what others want from
our world). `HintStatus`: 0 unspecified, 10 no priority, 20 avoid, 30 priority, 40 found.

### 1.7 Transport facts

*   Default port 38281. The server offers permessage-deflate with `server_max_window_bits=11,
    client_max_window_bits=11, memLevel 4` ([ms L60-64][ms-deflate]). The spec says: *"Websocket
    connections should support per-message compression. Uncompressed connections are deprecated
    and may stop working in the future."* (added by [ap#4540], Jan 2025).
*   The server uses Python `websockets` 13.1 ([requirements.txt][ap-req]) with default keepalive.
    It sets no ping arguments ([ms L2853-2859][ms-deflate]), so the defaults apply: ping every
    20 s, close if no pong within 20 s. *Uncertain: defaults stated from the websockets docs, not
    re-verified for 13.1.* The client must answer pings promptly; that is the job of the I/O thread.
*   Client max incoming message: CommonClient allows 16 MiB ([L311][cc-maxsize]). Do the same.
*   CommonClient also sends an application-level keepalive (`Bounce{slots:[own]}` every 100 s)
    because "some ISPs drop TCP connections if no payload is sent" ([L856-866][cc-keepalive]).
    wswrap pings every 25 s with a 10 s pong timeout ([wswrap L240-284][wswrap-ping]).
*   "Adding games" hard requirements ([adding games.md § Hard Requirements][ap-addgames]):
    handle both ws and wss; reconnect when the connection drops; **let the user change the port**
    (webhost rooms can lose their port); send goal; resend offline checks on connect; handle any
    item any number of times; handle items with no player/location (server-created); keep an index
    to resync; receive items sent while offline.

---

## 2. Correctness cases and the spec-correct handling

### 2.1 Choosing `items_handling` (decides several cases below)

| Mode | Pros | Cons |
| --- | --- | --- |
| **0b111 full remote** (recommend for runtime-replacement mods like Code Vein) | One code path: all items, including own-world and starting inventory, come through the indexed list. Pickups only send checks. Reloading an older save re-derives own-world items correctly. `!release` / co-op checks of own-world locations still deliver the item. `!getitem` works. | Own-world items need a live connection (offline pickups are granted on reconnect). |
| 0b001 / 0b011 local items | Own items work offline (static randomizers such as DS3 bake them into the game) | Own-world items found by a co-op partner, by `/send_location`, or by release are **not** delivered ([spec § Coop][spec]; `send_items_to` puts own-world items only into the remote list ([ms L1211-1216][ms-sit])). You must also handle start inventory yourself (0b100 off) or prepend it (0b101). |

fswap uses `OtherWorlds{own_world:false, starting_inventory:true}` (0b101) because its static
randomizer bakes own items into DS3's params ([fswap core.rs L78-90][fsw-core]). That fits a
patched game, not a runtime mod. If a game layer chooses local items, the core must support it,
but then the game layer owns "grant at pickup" and the server's `received_items` excludes those
items.

### 2.2 Case table

| # | Case | Correct handling | State used |
| --- | --- | --- | --- |
| C1 | **Items sent while disconnected** | Nothing special. On Connected the server sends the full list (index 0). Grant `list[applied_count:]`. | `applied_count` (save) |
| C2 | **Game reloaded from an earlier save** | Because `applied_count` lives *in* the save, reloading restores the old count and the items applied after that save are re-granted, which is correct because the inventory also reverted. A sidecar that is updated on every grant (not at save time) breaks this: after a reload the inventory is missing items the counter says were applied. | `applied_count` atomic with game save |
| C3 | **Duplicate items** | Grant every index. Never dedupe on `(item, location, player)` ([mcn#46]); admin `/send_multiple` creates up to 100 identical items. The game layer MUST handle receiving any item any number of times (for unique items, convert extras into something harmless, but still advance the count). | — |
| C4 | **New save vs continue** | New save: unbound state, `applied_count = 0`. Bind to (seed, slot, items_handling) at first successful Connected while in that save. All items are granted from index 0, and previously checked locations stay checked server-side. fswap resets its state when returning to the main menu so a new file starts clean ([fswap save_data.rs L56-69][fsw-save]). | binding in save |
| C5 | **Seed/slot mismatch with the save** | Compare `RoomInfo.seed_name` (before Connect) and the slot name with the save binding. On mismatch: do not Connect as a player (or connect but **disable grants and checks**) and show a blocking error naming both seeds. fswap checks room seed vs save seed vs config seed with distinct messages ([fswap core.rs L225-260][fsw-seed]). Never bind to host:port, which can change. Sending checks from a save bound to seed A into room B would corrupt B, since all Code Vein seeds share location IDs. | `seed_name`, `slot_name` in save |
| C6 | **Offline location checks** | Append every check to a per-(seed, slot) journal **immediately** (fsync), then send if connected. On every Connected, send `LocationChecks(journal ∪ checks derivable from the save)`. Idempotency makes resending safe. CommonClient resends all `locations_checked` on Connected ([L1055-1058][cc-connected]); apclientpp only flushes an **in-memory** queue ([apcpp L1503-1509][apcpp-connected]). | journal (sidecar, append-only, never rolled back) |
| C7 | **Reconnect / backoff** | Auto-reconnect on socket loss with exponential backoff (apclientpp: 1.5 s doubling, cap 15 s ([L1729-1737][apcpp-connect]); CommonClient: 5 s doubling, no cap ([L936-941][cc-loop])). **Recommend:** 1, 2, 4, 8, 15 s cap, ±20 % jitter, reset on Connected. **Do not auto-reconnect** after InvalidSlot/InvalidGame/IncompatibleVersion/InvalidItemsHandling (CommonClient sets `disconnected_intentionally`). On InvalidPassword, ask the user. A manual "reconnect now" and an editable host:port must exist. | address in config sidecar |
| C8 | **Server restart** (from its `.apsave`) | `received_items` is persisted by the server ([ms get_save L744-750][ms-save]), so after reconnect the full index-0 list matches and only the tail is granted. Resend checks and goal anyway. | — |
| C9 | **Server state rollback** (room re-hosted from the multidata without its save, `--disable_save`, a host restoring an old save) | Same `seed_name`, but the list may be **shorter** than `applied_count` or ordered differently. Detect it with `applied_count > list.size()` or (recommend, our own addition, not in spec) a running hash of applied items that no longer matches the prefix. Then: resend all checks (rebuilds server state, possibly reordered), **do not re-grant**, warn the user, and re-baseline on the user's choice. | `applied_count` + `applied_hash` |
| C10 | **Room switch** | A different `seed_name` is C5. The same seed in a new room is C8/C9. CommonClient resets all session state when `(seed, team, slot)` changes between connections ([L1038-1042][cc-connected], `reset_session_state` [L486-500][cc-reset]). Do the same in the core: clear the session item list, checked/missing sets and hints, and reload the persisted state for the new binding. | — |
| C11 | **Items arriving during loading screens/menus/cutscenes** | Network side: always accept into the session list. Game side: grant only when the game layer reports `can_grant()` (player pawn valid, not loading, not in a cutscene, not dead, inventory UI safe). fswap waits 10 s after the world loads and grants at most one item per second ([shared core.rs L16-18, L317-343][fsw-score]; [ds3 core.rs L307-357][fsw-items]). Increment `applied_count` in the **same game-thread tick** as the successful grant, so a save can never happen between the grant and the increment. | — |
| C12 | **DeathLink loops** | (a) Ignore Bounced deaths whose `time` you sent (the echo). Keep a small set of sent timestamps, not just the last one. (b) A death *caused by* a received DeathLink must not send a DeathLink. (c) Grace window: fswap ignores sends and receives for 30 s after either ([ds3 core.rs L17-19, L441-468, L555-562][fsw-dl]). (d) Drop (don't queue) DeathLinks that arrive while not in gameplay, or the player dies on load. (e) Game-specific "saved from death" mechanics (fswap#46: an HP-0 revive sent a death) belong to the game layer: report a death only when it is a real death. (f) Gate everything on slot_data's death_link option plus the `DeathLink` tag via ConnectUpdate. | session only (optionally an amnesty counter in the save, as fswap does) |
| C13 | **Collect / release** | **Collect** (by me): the server checks other worlds' locations holding my items, so I receive them as normal ReceivedItems. **Release** (by me): all my locations are marked checked; I get `RoomUpdate.checked_locations`, other players get their items, and with 0b010 I get my own-world items too. **Others' release/collect**: normal ReceivedItems. Client handling: nothing special for items. Optionally mark remotely checked locations as collected in-world (hide pickups, show them as already collected). Permissions are in RoomInfo/RoomUpdate `permissions`. | — |
| C14 | **Remote vs local items** | See 2.1. With 0b010 set, **do not also grant the real item at pickup**, or the player gets it twice. With 0b010 unset, grant own-world items at pickup and accept that co-op/release won't deliver them. | `items_handling` in save |
| C15 | **"Item from yourself"** | With 0b010, own-world pickups arrive as ReceivedItems with `player == own slot`. Show "You found your X". **Do not filter `player == self`**: `!getitem` items also have `player == own slot` (location −1) and the server already applied the items_handling filter ([ms L1760][ms-getitem]). | — |
| C16 | **Goal completion resend** | Persist `goal_reached` (or derive it from game flags as fswap does ([ds3 core.rs L565-578][fsw-goal])). Send `StatusUpdate{30}` on detection, and again on **every** Connected. CommonClient does this ([L1069-1070][cc-connected]); apclientpp does not: a status set while not slot-connected is stored and never sent ([apcpp L933-948][apcpp-status]). | save flag |
| C17 | **Index mismatch mid-session** | `index > expected`: a packet was missed (shouldn't happen on one TCP stream; it does after client bugs). Send `Sync` + `LocationChecks(all)`. The spec allows accepting the packet meanwhile; recommend *not* to (CommonClient doesn't ([L1084-1097][cc-ri])), and to wait for the index-0 reply. `0 < index < expected`: overlapping or duplicate delivery, so apply only the indices ≥ expected. (archipelago_rs appends regardless and would duplicate ([client.rs L902-937][aprs-ri]); apclientpp leaves it to the app.) | session list |
| C18 | **Sync with nothing received** | The server sends no reply when the list is empty. Never block on a Sync/Connected reply for ReceivedItems. | — |
| C19 | **Large first message / slow reader** | Drain the socket continuously on the I/O thread with no small fixed buffers: [mcn#150] (1 KB buffer, 600-800 KB data package → TCP zero window → server drop → reconnect loop), and the same deathloop is the motivation of [ap#5352]. | — |
| C20 | **Unknown or new fields/packets** | Ignore unknown `cmd`s and fields. Display unknown PrintJSON types as plain text (spec). Unknown `permissions` values must not throw (CommonClient guards this, [L651-658][cc-perm]). | — |

### 2.3 What to persist, and where

| Datum | Where | Why |
| --- | --- | --- |
| `seed_name`, `slot_name` (original name), `team`, `slot` | **Game save** (or a save-synchronous sidecar) | Binds the save to a multiworld (C5). |
| `items_handling` used | Game save | The index only means something under the same flags (§1.2). |
| `applied_count` (+ `applied_hash`) | **Game save, written atomically with it** | C1, C2, C9. This is the field that must roll back with the save. |
| `goal_reached` | Game save (or derived from game flags) | C16. |
| Checked-location journal | **Sidecar per (seed, slot), append-only, never rolled back** | C6. A check, once made, is permanent server-side, so local memory of it should be too. Reloading an older save must not "uncheck". |
| Server host:port, slot name, (password, opt-in) | Sidecar config | C7; the port may change. Store a password only if the user opts in (plain text on disk). |
| Data package | Shared AP cache | §1.4 |
| UUID | Shared AP cache `common.json` (`uuid` key) or own config | Informational only. |

"Save-synchronous sidecar": if the game save format can't carry extra data, write
`<savefile>.ap.json` from a hook **on the game's own save routine**, with the game save's slot
index and a token that also lives in the save or is derived from it (its timestamp or byte
hash). On load, if the token doesn't match, the sidecar belongs to another version of the save:
refuse to grant and report it. fswap embeds a bincode blob in the save via a save/load hook
([save_data.rs L44-92][fsw-save]) and warns on size mismatch. This is the preferred approach. Its
failure mode on Sekiro (DRM-protected saves) is exactly [fswap#34].

---

## 3. How mature clients do it

### 3.1 apclientpp (C++, header-only, MIT) ([repo][apcpp])

*   **API shape:** `APClient(uuid, game, uri, certStore)`, `set_*_handler` callbacks, `poll()`
    each frame, and everything fires inside `poll()`. "While inside poll other threads may not
    access the instance." It is **single-threaded and game-thread-polled**: socket I/O (and
    therefore ping/pong) only advances when the game calls `poll()`.
*   **Good:** wss/ws auto-try when no scheme is given; wss first unless `AP_PREFER_UNENCRYPTED`, and
    it alternates on each error ([L157-178][apcpp-uri], [L1680-1693][apcpp-onerror]). Backoff
    1.5 s→15 s. Uses the **shared data package cache** by default (`DefaultDataPackageStore`).
    Queues checks, scouts and hints while not connected and flushes them on Connected. Optional
    valijson schema validation. Exposes `NetworkItem.index`. `render_json` for PrintJSON.
*   **Pitfalls found:**
    *   `ReceivedItems` handler just forwards items with indices ([L1566-1579][apcpp-ri]). No
        index-0 reset or mismatch detection; **resync is entirely the app's job**.
    *   `StatusUpdate` while disconnected sets `_clientStatus` but nothing ever sends it later
        ([L933-948][apcpp-status]; `_clientStatus` has no other reader) → **lost goal**.
    *   The check queue is in memory only and `reset()` clears it ([L1272-1290][apcpp-reset]). A
        game restart while offline loses checks unless the game resends from its save.
    *   It marks locations checked locally before the server confirms (unless
        `set_receive_own_locations`).
    *   Transport: wswrap → websocketpp (last release 0.8.2, April 2020; 486 open issues) + asio
        (version-sensitive: "not all websocketpp versions are compatible to all asio versions") +
        OpenSSL + zlib. Compression has "no context takeover". Certs: a bundled CA file or the
        Windows ROOT store loaded via `CertOpenSystemStoreA` ([wswrap L308-353][wswrap-tls]).
*   Used by the original DS3 client (Marechal-L), the Witness randomizer, and the Lua and GameMaker
    wrappers.

### 3.2 fswap/from-software-archipelago-clients (Rust, on archipelago_rs) ([repo][fsw])

*   **Structure worth copying:** `shared::CoreBase` owns the connection, the log buffer and an
    **event buffer that only drains into game logic once a save is loaded and a grace period has
    passed** ([shared core.rs L150-222, L317-343][fsw-score]). Fatal errors (e.g. a seed conflict)
    latch and disable in-game processing while the overlay shows them. A per-game `Core` trait
    implements `update_live()`.
*   **Items:** `items_granted` stored in-save. Each tick, it grants the first received item with
    `index >= items_granted`, at most one per second, and increments in the same tick
    ([ds3 core.rs L292-357][fsw-items]).
*   **Locations:** derived from game state. Placeholder items in the inventory are converted and
    recorded in in-save `locations`, then `mark_checked(all)` is sent whenever the set grows
    ([L362-437][fsw-items]).
*   **Seed check:** room vs save vs local config, with distinct error messages
    ([L225-260][fsw-seed]).
*   **DeathLink:** a 30 s grace window both ways, ignore when `source == own name`, an amnesty
    counter in the save ([L441-562][fsw-dl]).
*   **Pitfalls:** `locations_sent` is a per-process counter, so after a mid-session reconnect checks
    are only resent once the set grows again. It does survive restarts because the counter resets
    to 0. `sent_goal` is not re-sent after a reconnect. Both are harmless only because the server
    persists them. Issues: [fswap#34] (index not persisted on Sekiro, so everything is re-granted),
    fswap#46 (DeathLink vs revive mechanic). Its `MainMenu` handler resets `items_granted` to 0, so
    correctness depends on the save hook always firing on load.

### 3.3 archipelago_rs (Rust, v3.0.1) ([repo][aprs])

*   Non-blocking poll style (`Connection::update()` returns events) on tungstenite. TLS via rustls
    or native-tls. Its README says *"the official Archipelago server requires TLS"*. With no scheme
    it tries `wss://` then `ws://` ([client.rs L82-131][aprs-ri]). It keeps `received_items` with
    per-item index, clears it on index 0, and sends `Sync` when `index > len`, but **without** the
    accompanying LocationChecks the spec pairs with Sync. It **appends even when `index < len`**,
    which would duplicate entries on overlap ([L902-937][aprs-ri]). **No permessage-deflate**.
    Response-style requests (scouts, Get) return `oneshot` receivers, a nice API for a UI.

### 3.4 Archipelago.MultiClient.Net (C#) ([repo][mcn])

*   `ReceivedItemsHelper`: index 0 resets; `Count != index` triggers Sync
    ([ReceivedItemsHelper.cs L150-161][mcn-rih]).
*   Historic and open AP-correctness bugs worth learning from:
    *   [mcn#46]: identical NetworkItems compared equal and were **dropped**; the next mismatch
        resync then re-delivered the wrong items. *Lesson: identity = index.*
    *   [mcn#86] (open): `AllItemsReceived` occasionally contains a null entry. *Lesson: one writer
        thread, and expose immutable snapshots.*
    *   [mcn#150] (open, Dec 2026): a 1 KB receive buffer stalls on large DataPackages, so the
        server drops the client and it loops reconnecting.
    *   [mcn#132] (open): blocking `CompleteLocationChecks` hangs when the socket is closed.
        *Lesson: game-facing calls must be fire-and-forget enqueues.*
    *   [mcn#43]: synchronous data-storage reads inside the socket thread deadlocked. *Lesson: never
        block in callbacks.*
    *   [mcn#120] (open): the `ItemsHandlingFlags` enum is missing the single-bit values.
*   Exposes a `DeathLinkService` and data storage helpers; heavily used by Unity/BepInEx mods.

### 3.5 Reference CommonClient (Python) ([CommonClient.py][cc])

Treat it as the behavioural spec where the doc is vague:

*   `server_loop`: a missing scheme becomes `ws://`; on `InvalidMessage` (probably TLS) it retries
    as `wss://` ([L887-923][cc-loop]). It connects with `ping_interval=None` (it relies on the
    server's pings plus its 100 s Bounce keepalive).
*   On `RoomInfo`: seed-mismatch error if `ctx.seed_name` is set and differs. Prepares the data
    package by checksum, then authenticates.
*   On `Connected`: reset session state if `(seed, team, slot)` changed. Resend **all**
    `locations_checked` and `locations_scouted`. Get+SetNotify on `_read_hints_*` and name-group
    keys. Resend goal if `finished_game`. Replace missing/checked sets from the packet
    ([L1033-1082][cc-connected]).
*   `check_locations` sends only `missing − pending` ([L559-565][cc-check]). That is an
    optimisation; resending is still safe.
*   `ReceivedItems`: index 0 → clear; mismatch → Sync + LocationChecks and *drop* the packet;
    match → append ([L1084-1097][cc-ri]).
*   `ConnectionRefused`: InvalidSlot/InvalidGame/IncompatibleVersion stop auto-reconnect;
    InvalidPassword prompts ([L1010-1031][cc-connected]).

### 3.6 Pattern summary

| Behaviour | CommonClient | apclientpp | archipelago_rs | MCN | fswap app | **Our core** |
| --- | --- | --- | --- | --- | --- | --- |
| index-0 reset | yes | app | yes | yes | via lib | yes |
| mismatch → Sync | Sync+Checks | app | Sync only | Sync | via lib | Sync+Checks |
| persisted applied index | n/a (no game) | app | app | app | in-save | in-save (game layer stores the blob) |
| offline checks survive restart | no (memory) | no | no | no | in-save | journal sidecar |
| goal resent on reconnect | yes | **no** | app | app | no (per process) | yes |
| wss-then-ws | ws→wss on InvalidMessage | wss↔ws | wss→ws | — | via lib | wss→ws, remember |
| permessage-deflate | yes | yes (no ctx takeover) | **no** | yes | via lib | yes |
| I/O independent of game thread | asyncio | **no** (poll) | **no** (poll) | yes (thread) | no | **yes** |

---

## 4. Networking stack for an in-game C++ DLL on Windows

### 4.1 Requirements

*   **wss is mandatory** for archipelago.gg (ws dropped Jan 2023, [apcpp#9]; archipelago_rs README:
    "the official Archipelago server requires TLS"). **Plain ws is mandatory** for local and many
    self-hosted servers (MultiServer is plain unless `--cert`; webhost rooms are TLS only if the
    host configured `SELFLAUNCHCERT` ([`WebHostLib/__init__.py` L42-43][ap-whcert])). Each port is one
    or the other, so the client must try both.
*   **permessage-deflate: required in practice soon.** Deprecated-uncompressed is in the spec, and
    [ap#5352] (open since Aug 2025, last activity Dec 2026) would stop serving data packages to
    uncompressed connections. Payloads compress ~80 % per the PR discussion. The server negotiates
    11-bit windows. The client must honour the negotiated `client_max_window_bits` when
    compressing; any inflater can read 11-bit streams.
*   Cross-compile with **clang-cl + lld-link from Linux against the MSVC SDK** (no MinGW). Static
    CRT linking into one DLL. MIT-compatible licences. Small binary. Maintained.
*   TLS trust: Windows root store, which must also work **under Wine/Proton** (Steam Deck players).
    *Uncertain:* Wine's crypt32 populates the `Root` store from host CA certs; verify in testing.

### 4.2 Options

| Option | wss / TLS | Deflate | clang-cl from Linux | Size (rough, static) | Licence | Maintenance | Verdict |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **apclientpp stack** (wswrap + websocketpp + asio + OpenSSL + zlib) | OpenSSL; Windows ROOT store loaded manually | yes, no context takeover | header-only parts are fine. **OpenSSL is the pain**: Perl Configure + nmake-style build, cross-building for VC-WIN64A with clang-cl from Linux is fiddly (*uncertain, untested*). websocketpp ↔ asio version pinning (websocketpp uses APIs removed from newer asio) | OpenSSL libcrypto+libssl ≈ 3-5 MB, plus asio/websocketpp code | MIT + BSD-3 + BSL + Apache-2.0 + zlib | websocketpp effectively unmaintained (0.8.2, 2020) | Works (shipped DS3 client), but heaviest and most brittle to build. |
| **WinHTTP WebSocket API** (Win 8+) | SChannel, system store, zero deps; Wine implements it | **no**. The API exposes no extension negotiation ([WinHttpWebSocketCompleteUpgrade][winhttp]), and Microsoft's own libHttpClient routes compressed connections to a different transport ([libHttpClient#965][lhc965]) | trivial (`winhttp.lib`) | ~0 | system | MS | Smallest. Uncompressed only: deprecated, and at risk from [ap#5352]. **Fallback only.** |
| **IXWebSocket** + mbedTLS 3 + zlib | mbedTLS (default on Windows) or OpenSSL; `caFile = "SYSTEM"` loads the Windows ROOT store via `CertOpenStore` ([IXSocketMbedTLS.cpp L60-70][ix-mbed]); host verification | yes (zlib). Parses `server/client_max_window_bits` from the response ([IXWebSocketPerMessageDeflateOptions.cpp][ix-pmd]) | plain CMake C/C++11; mbedTLS and zlib are plain CMake C. *Expected* to build with clang-cl (*uncertain, untested; Winsock only*) | mbedTLS ≈ 0.4-0.8 MB + zlib ≈ 0.1 MB + IX ≈ 0.3 MB (*estimates*) | BSD-3 + Apache-2.0 (mbedTLS 3) + zlib | IX: low activity (1 commit in 2026, last push 2026-11-26), not archived | **Recommended.** Owns its own I/O thread per socket (fits §6), auto-reconnect is available but we'll drive it ourselves. |
| libcurl WebSocket (`curl_ws_*`) + Schannel | Schannel, zero OpenSSL | **no** ("Support compression (`CURLWS_COMPRESS`)" is future work; 64 KB frame cap) ([curl ws docs][curlws]) | CMake, OK | ~0.5-1 MB | curl (MIT-like) | very active | Same compression gap as WinHTTP. No. |
| libwebsockets | OpenSSL/mbedTLS/wolfSSL | yes | CMake, large config surface | ~0.5-1 MB + TLS | MIT | active | Viable but heavy event-loop C API; second choice. |
| Boost.Beast | asio::ssl → OpenSSL | yes (bundled zlib port) | header-only but drags in Boost + OpenSSL | large | BSL-1.0 | active | OpenSSL problem again. No. |
| Own RFC 6455 client over SChannel + miniz | SChannel via SSPI | ours | trivial deps | smallest with compression | ours | ours | ~1-2 kLoC of security-sensitive code (SSPI TLS loop is notoriously fiddly). Only if IX fails. |

### 4.3 Recommendation

1.  Define a tiny `ITransport` interface (connect(url), send(text), close, callbacks for
    open/message/close/error) so the protocol core never sees a socket library.
2.  Implement it with **IXWebSocket (mbedTLS 3.x, zlib)**: `caFile="SYSTEM"`, permessage-deflate
    enabled, IXWebSocket's own auto-reconnect disabled, ping interval ~25 s, `maxMessageSize`
    ≥ 16 MiB. Vendor all three as pinned git submodules or FetchContent with hashes, built
    with the same clang-cl toolchain file.
3.  Keep a **WinHTTP transport** behind the same interface as a compile-time fallback
    (wss/ws, no compression). It is useful if mbedTLS or Proton cert issues appear, and as a second
    implementation for transport-conformance tests.
4.  URL handling: an explicit scheme wins. Otherwise try wss then ws per host (as
    apclientpp/archipelago_rs do) and cache the winner for that host:port in the config sidecar.
    Treat a TLS handshake failure *or* an HTTP-level garbage response as "try the other scheme".
5.  Ship licence texts for mbedTLS (Apache-2.0 NOTICE), zlib and IXWebSocket (BSD-3) with the mod.

Verify in the integration suite: the negotiated `Sec-WebSocket-Extensions` against MultiServer
(window bits 11), a wss handshake against archipelago.gg (a manual test with a real room), and
the system cert store under Proton.

---

## 5. Testing strategy

### 5.1 Running a real AP server on Linux

*   **Release build:** `Archipelago_0.6.8_linux-x86_64.tar.gz` / `.AppImage` from
    [releases][ap-rel] (ships `ArchipelagoGenerate`, `ArchipelagoServer`, ...). On NixOS the
    AppImage needs `appimage-run`/`steam-run`. The tarball is easier in a FHS env.
*   **From source** (preferred for CI and for loading a dev apworld): Python **3.12-3.13**
    ([ModuleUpdate.py L8-17][ap-mu]), `python ModuleUpdate.py` (installs `requirements.txt`:
    websockets 13.1, orjson, cython, ...). On NixOS: a dev-shell with `python313` + a venv, or a
    Nix derivation. Pin the AP commit/tag per test run.
*   **Generate:** write `players/*.yaml` (`name`, `game`, `<game>: {}` options), then
    `python Generate.py --player_files_path players --outputpath out --seed N` →
    `out/AP_<seed>.zip`. AP's own harness does exactly this ([test/hosting/generate.py][ap-thgen]).
*   **Serve:**
    `python MultiServer.py out/AP_*.zip --host 127.0.0.1 --port 38281 [--savefile f.apsave]
    [--disable_save] [--log_network] [--cert c.pem --cert_key k.pem] [--release_mode ...]
    [--collect_mode ...]`
    ([ms L2709-2769][ms-args]). Item cheat is on by default (`disable_item_cheat: False`).
*   **Drive it from the harness via stdin** (AP's `test/hosting/serve.py` uses a pipe the same way
    ([serve.py][ap-thserve])): `/send <player> <item>`, `/send_multiple <n> <player> <item>`,
    `/send_location <player> <location>`, `/release <player>`, `/collect <player>`,
    `/hint ...`, `/alias`, `/save`, `/exit`.
*   Before the Code Vein apworld exists, test the core with a built-in world: e.g. 2× **APQuest**
    (`worlds/apquest`, a teaching world with its own client) or ChecksFinder. Our test client
    connects as game `"APQuest"`. Later, add the in-development Code Vein apworld to the AP checkout
    (or as `.apworld` in `custom_worlds/`).

### 5.2 Scripted second player

A ~200-line Python bot on `websockets.sync.client` (copy the shape of AP's
[test/hosting/client.py][ap-thclient]): connect as slot 2, read `LocationScouts` results or the
spoiler to find which of its locations hold slot-1 items, and expose scripted actions: check
location X, send N checks in a burst, send DeathLink, `Say`, `Set` data storage, disconnect, and
reconnect. Combined with the server's stdin it covers every inbound case without a second game.

### 5.3 Test layers

1.  **Unit (no network, no game), the bulk of the tests.** The protocol `Session` is a pure state
    machine: `on_packet(json, now)` / `on_socket_open/close(now)` / `tick(now)` produce
    `outbound packets + events`. Tests use a fake transport and clock. Cover every case C1-C20 with
    a `FakePersistence`: index-0 replace, mismatch → Sync+Checks, overlap, identical items,
    goal-resend, journal flush order, seed mismatch blocks Connect, refusal kinds and the
    reconnect policy, ws/wss alternation, DeathLink echo suppression, `items_handling` change
    invalidating the binding, rollback detection.
2.  **Golden transcripts.** Record real server frames with `--log_network` (and a client-side
    frame log) for the main scenarios. Replay them into the Session in unit tests, so protocol
    drift shows up when AP updates.
3.  **Integration (real MultiServer + bot, headless core, no game).** A small `ap-core-cli` test
    executable (built natively on Linux; the core must not depend on Windows except in transports)
    plus a Windows build run under Wine to exercise the real IXWebSocket/WinHTTP transport. A
    `FakeGame` grants items into an in-memory inventory and saves/loads snapshots, so C2 (reload
    an older save) is testable without Code Vein. Fault injection: kill the server and restart
    from `.apsave` (C8); restart **without** the save (C9); kill the client between check and ack;
    change the port (C7); wrong password; wrong seed (C5); a 1 MB data package (C19); a TLS server
    with a self-signed cert (test-only CA option).
4.  **In-game checklist** (manual, per game, §6.4), including a Proton run.

---

## 6. Recommendation: shape of the shared core

### 6.1 Components

```text
apcore/
  protocol/   types.hpp (NetworkItem, NetworkPlayer, NetworkSlot, Hint, Version, enums),
              packets.hpp (to/from nlohmann::json; tolerant of unknown fields)
  session/    Session: pure state machine (no I/O, no threads, injectable clock)
              ItemLedger: session item list + applied_count/hash reconciliation
              LocationTracker: journal ∪ server checked/missing, resend policy
              ReconnectPolicy, UrlResolver (wss/ws per host)
  data/       DataPackageCache (shared AP cache dir, atomic writes), NameResolver
              (game-aware item/location/player names), TextRenderer (PrintJSON → RichText spans)
  transport/  ITransport; IxTransport; WinHttpTransport; FakeTransport (tests)
  client/     Client: owns I/O thread + Session; thread-safe command queue in,
              event queue + state snapshot out; poll() for the game thread
  persist/    IPersistence (implemented by the game layer), JsonSidecar helpers
```

Dependencies: nlohmann/json (MIT), IXWebSocket, mbedTLS, zlib. No valijson (validate by hand
where it matters). No Windows headers outside `transport/`.

### 6.2 Threading model

*   **I/O thread (owned by the core):** transport callbacks, JSON parse/serialise, the whole
    `Session` (handshake, auto-replies such as Sync and resend-on-Connected, reconnect timers,
    keepalive), data-package fetch and cache I/O. It keeps working while the game thread is blocked
    in loading, so the connection survives loads and offline checks flush as soon as possible.
*   **Game thread:** calls `client.poll()` once per frame (cheap: swap two queues and copy a
    snapshot), then handles events and performs grants. All game-facing calls (`check_locations`,
    `goal_reached`, `say`, `send_death`, `scout`, `set_data`) are **non-blocking enqueues**
    ([mcn#132], [mcn#43]). Replies to request/response packets (scouts, Get) come back as events
    carrying a request id. Optionally add a future-like handle.
*   **Invariant:** only the game thread mutates `applied_count`. The I/O thread only grows the
    session item list. The game thread reads it through `poll()`.

### 6.3 Interfaces

```cpp
namespace apcore {

struct SaveBinding {                  // lives in the game save (or save-synchronous sidecar)
  std::string seed_name, slot_name;   // slot_name = original name used in Connect
  int team = -1, slot = -1;
  int items_handling = 0b111;
  int64_t applied_count = 0;          // ReceivedItems index already granted
  uint64_t applied_hash = 0;          // running hash of (item,location,player) for [0, applied_count)
  bool goal_reached = false;
};

class IPersistence {                  // implemented by the game layer
 public:
  virtual ~IPersistence() = default;
  // Game save (rolls back with the save). nullopt = no save loaded (main menu).
  virtual std::optional<SaveBinding> current_binding() = 0;
  virtual void store_binding(const SaveBinding&) = 0;        // called on game thread only
  // Sidecar, per (seed, slot), append-only, never rolled back.
  virtual void journal_checks(const std::string& seed, const std::string& slot,
                              std::span<const int64_t> locations) = 0;
  virtual std::vector<int64_t> load_journal(const std::string& seed, const std::string& slot) = 0;
};

enum class ConnState { Disconnected, Connecting, SocketOpen, RoomInfo, Authenticating,
                       SlotConnected, Refused, Blocked /* seed/slot mismatch; no auto-retry */ };

// Events consumed by the game layer and by any UI (native or ImGui) — data only, no rendering.
using Event = std::variant<
  ConnStateChanged{ConnState state; std::string reason;},
  RoomInfoEv{std::string seed_name; Version server, generator; Permissions perms; bool password;},
  SlotConnected{json slot_data; int team, slot; std::vector<NetworkPlayer> players;},
  SlotRefused{std::vector<std::string> errors; bool recoverable;},
  BindingProblem{enum {SeedMismatch, SlotMismatch, ItemsHandlingChanged, ServerRolledBack} kind; std::string detail;},
  ItemsAvailable{int64_t first_ungranted; int64_t total;},  // poll pending_items() for content
  LocationsCheckedRemotely{std::vector<int64_t> ids;},      // co-op, release, /send_location
  Message{RichText text; PrintJsonType type; std::optional<ItemSendInfo> item;},
  HintsChanged{std::vector<Hint> hints;},
  DeathLinkReceived{std::string source, cause; double time;},
  ScoutResult{uint64_t request_id; std::vector<NetworkItem> items;},
  DataStorage{uint64_t request_id; std::map<std::string, json> values;},
  SetReplyEv{std::string key; json value, original_value; int slot;},
  Warning{std::string text;}>;

class Client {
 public:
  Client(Config, std::unique_ptr<ITransport>, IPersistence&);
  // game thread:
  std::vector<Event> poll();
  void on_save_loaded();              // re-reads current_binding(); binds if unbound & connected
  void on_save_unloaded();            // main menu: stop granting; keep socket
  std::span<const ReceivedItem> pending_items() const;   // [applied_count, total), with index
  void mark_granted(int64_t index);   // must equal applied_count; updates count+hash via store_binding
  void check_locations(std::span<const int64_t>);        // journals first, then sends/queues
  void goal_reached();                // persists, sends now and on every Connected
  void send_death(std::string cause); void set_deathlink(bool);
  void say(std::string);              uint64_t scout(std::span<const int64_t>, int create_as_hint = 0);
  uint64_t get(std::vector<std::string>); void set(...); void set_notify(...);
  void connect(std::string url, std::string slot, std::optional<std::string> password);
  void disconnect();
  Snapshot snapshot() const;          // state, players, slot_info, checked/missing, hint points, perms
  NameResolver& names();              // item/location/player names for UI
};
}
```

Notes:

*   `mark_granted(i)` enforces in-order application (`i == applied_count`), so a game layer can't
    skip or reorder. A grant that fails in game (inventory full) must either retry later or be
    converted and still marked. Don't silently skip.
*   Rate limiting and "safe to grant" are **game-layer policy**. The core offers
    `pending_items()` only while a matching binding is loaded. A per-game `min_grant_interval`
    helper (fswap: 1 s) is fine.
*   The `Message` event carries already-resolved RichText spans (`{text, kind: player/item/location/
    entrance/color, flags, player, is_self}`). A native UI and an ImGui overlay can both render
    that without knowing AP.
*   Logging: a pluggable sink plus a frame logger behind a flag (redact the password).

### 6.4 Checklist every game mod must pass

Connection

*   [ ] Connects to `ws://localhost:38281` and to a `wss://` archipelago.gg room; with no scheme it
        finds the right one; negotiated permessage-deflate shows in logs.
*   [ ] Host/port editable in-game or in config without losing the save binding.
*   [ ] Survives a 60 s loading screen without disconnecting (I/O thread answers pings).
*   [ ] Auto-reconnects with capped backoff after the server is killed and restarted; no reconnect
        storm; no auto-retry after InvalidSlot/InvalidGame/IncompatibleVersion; prompts on
        InvalidPassword.
*   [ ] Sends `version` with `class: "Version"`; refused cleanly against a too-new world
        `required_client_version`.

Items

*   [ ] Items sent while the game was closed are all granted exactly once on next connect.
*   [ ] Ten identical items via `/send_multiple 10` arrive as ten grants.
*   [ ] A `!getitem` / `/send` item (location −1, player self or 0) is granted.
*   [ ] Starting inventory is granted exactly once per new save (0b100).
*   [ ] Own-world pickup: the item is granted once, via ReceivedItems, not twice.
*   [ ] Items arriving in menus/loading/cutscenes are deferred, then granted; none lost.
*   [ ] Save → receive 3 items → reload the earlier save → the 3 items are granted again (and only
        those).
*   [ ] Quit without saving after receiving items → on relaunch they are granted again.
*   [ ] Server restarted from `.apsave` → nothing re-granted.
*   [ ] Server restarted without its save → warning, no mass re-grant.
*   [ ] Changing `items_handling` (if a game ever does) invalidates the binding with a clear
    message.

Locations

*   [ ] Checks made offline (server down, game then closed) are sent on the next connect.
*   [ ] Reloading an older save and re-picking a location doesn't break anything (idempotent).
*   [ ] A co-op partner's or `/send_location` check shows up as checked in-game (RoomUpdate).
*   [ ] `!release` / `!collect` behave per room permissions; collect delivers items.

Binding

*   [ ] Loading a save bound to seed A while connected to seed B blocks grants and checks with a
        clear message; it sends nothing to B.
*   [ ] A new save on a used slot starts at index 0, receives everything, and binds.
*   [ ] Main menu → different save → state switches correctly with no leakage.

Goal / DeathLink / text

*   [ ] Goal reached offline is reported on the next connect; goal is re-sent on every Connected.
*   [ ] DeathLink: dying sends one Bounce; our own echo is ignored; a received death kills once and
        does not send back; deaths in menus/loading are dropped; it respects the slot_data option.
*   [ ] PrintJSON with unknown type or unknown IDs renders without crashing; item colours follow
        flags.
*   [ ] Hints list updates live (SetNotify on `_read_hints_{team}_{slot}`).
*   [ ] Works under Proton (TLS cert store, file paths).

---

## 7. Open questions / uncertainties

*   Exact websockets 13.1 keepalive defaults on the server (20 s / 20 s assumed). Measure.
*   Whether IXWebSocket + mbedTLS builds cleanly with clang-cl/lld-link against xwin'd MSVC SDK.
    This is the first thing to spike.
*   Whether Wine/Proton's `Root` store is populated for mbedTLS's `CertOpenStore` path (and for
    WinHTTP).
*   [ap#5352] may be merged with different scope (data package only vs all uncompressed
    connections). Track it.
*   Code Vein specifics (where to hook save serialisation, whether arbitrary bytes can ride in the
    UE SaveGame) decide "in-save" vs "save-synchronous sidecar". Both satisfy the core interface.

[ap]: https://github.com/ArchipelagoMW/Archipelago/tree/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee
[spec]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/docs/network%20protocol.md
[spec-hs]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/docs/network%20protocol.md#archipelago-connection-handshake
[spec-sync]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/docs/network%20protocol.md#synchronizing-items
[ap-addgames]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/docs/adding%20games.md#hard-requirements
[ap-dp068]: https://github.com/ArchipelagoMW/Archipelago/commit/476b0a65
[ap-req]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/requirements.txt
[ap-mu]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/ModuleUpdate.py#L8-L17
[ap-uuid]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/Utils.py#L425-L446
[ap-dpcache]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/Utils.py#L379-L391
[ap-whcert]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/WebHostLib/__init__.py#L42-L43
[ap-rel]: https://github.com/ArchipelagoMW/Archipelago/releases/tag/0.6.8
[ap-thgen]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/test/hosting/generate.py
[ap-thserve]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/test/hosting/serve.py
[ap-thclient]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/test/hosting/client.py
[ap#4540]: https://github.com/ArchipelagoMW/Archipelago/pull/4540
[ap#5352]: https://github.com/ArchipelagoMW/Archipelago/pull/5352
[ms]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/MultiServer.py
[ms-deflate]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/MultiServer.py#L60-L64
[ms-ih]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/MultiServer.py#L255-L267
[ms-si]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/MultiServer.py#L590
[ms-save]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/MultiServer.py#L744-L750
[ms-sit]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/MultiServer.py#L1211-L1216
[ms-rlc]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/MultiServer.py#L1219-L1260
[ms-getitem]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/MultiServer.py#L1750-L1767
[ms-connect]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/MultiServer.py#L1955-L2033
[ms-cu]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/MultiServer.py#L2036-L2067
[ms-sync]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/MultiServer.py#L2069-L2075
[ms-status]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/MultiServer.py#L2321-L2335
[ms-bounce]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/MultiServer.py#L2224-L2275
[ms-send]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/MultiServer.py#L2490-L2503
[ms-args]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/MultiServer.py#L2709-L2769
[cc]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/CommonClient.py
[cc-maxsize]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/CommonClient.py#L311
[cc-reset]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/CommonClient.py#L486-L500
[cc-check]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/CommonClient.py#L559-L565
[cc-perm]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/CommonClient.py#L651-L658
[cc-dp]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/CommonClient.py#L673-L715
[cc-keepalive]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/CommonClient.py#L856-L866
[cc-loop]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/CommonClient.py#L869-L941
[cc-connected]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/CommonClient.py#L1007-L1082
[cc-ri]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/CommonClient.py#L1084-L1097
[cc-bounced]: https://github.com/ArchipelagoMW/Archipelago/blob/9694ed3596f1d1e1ff398356f23b10f6ad8d4fee/CommonClient.py#L1124-L1131
[apcpp]: https://github.com/black-sliver/apclientpp/tree/6b28cc1781006deae0e28c61752d11a83819585a
[apcpp-uri]: https://github.com/black-sliver/apclientpp/blob/6b28cc1781006deae0e28c61752d11a83819585a/apclient.hpp#L157-L178
[apcpp-status]: https://github.com/black-sliver/apclientpp/blob/6b28cc1781006deae0e28c61752d11a83819585a/apclient.hpp#L933-L948
[apcpp-reset]: https://github.com/black-sliver/apclientpp/blob/6b28cc1781006deae0e28c61752d11a83819585a/apclient.hpp#L1272-L1290
[apcpp-connected]: https://github.com/black-sliver/apclientpp/blob/6b28cc1781006deae0e28c61752d11a83819585a/apclient.hpp#L1484-L1564
[apcpp-ri]: https://github.com/black-sliver/apclientpp/blob/6b28cc1781006deae0e28c61752d11a83819585a/apclient.hpp#L1566-L1579
[apcpp-onerror]: https://github.com/black-sliver/apclientpp/blob/6b28cc1781006deae0e28c61752d11a83819585a/apclient.hpp#L1680-L1693
[apcpp-connect]: https://github.com/black-sliver/apclientpp/blob/6b28cc1781006deae0e28c61752d11a83819585a/apclient.hpp#L1695-L1737
[apcpp#9]: https://github.com/black-sliver/apclientpp/issues/9
[wswrap]: https://github.com/black-sliver/wswrap/tree/2fe4b74a23bd0edf87abea16f7f4f509898b64ce
[wswrap-ping]: https://github.com/black-sliver/wswrap/blob/2fe4b74a23bd0edf87abea16f7f4f509898b64ce/include/wswrap_websocketpp.hpp#L240-L284
[wswrap-tls]: https://github.com/black-sliver/wswrap/blob/2fe4b74a23bd0edf87abea16f7f4f509898b64ce/include/wswrap_websocketpp.hpp#L308-L353
[fsw]: https://github.com/fswap/from-software-archipelago-clients/tree/080e212022127aa3bcc5d960aa2cbbcb1eeeda59
[fsw-score]: https://github.com/fswap/from-software-archipelago-clients/blob/080e212022127aa3bcc5d960aa2cbbcb1eeeda59/crates/shared/src/core.rs
[fsw-core]: https://github.com/fswap/from-software-archipelago-clients/blob/080e212022127aa3bcc5d960aa2cbbcb1eeeda59/crates/shared/src/core.rs#L78-L90
[fsw-save]: https://github.com/fswap/from-software-archipelago-clients/blob/080e212022127aa3bcc5d960aa2cbbcb1eeeda59/crates/ds3-archipelago/src/save_data.rs
[fsw-items]: https://github.com/fswap/from-software-archipelago-clients/blob/080e212022127aa3bcc5d960aa2cbbcb1eeeda59/crates/ds3-archipelago/src/core.rs#L292-L437
[fsw-seed]: https://github.com/fswap/from-software-archipelago-clients/blob/080e212022127aa3bcc5d960aa2cbbcb1eeeda59/crates/ds3-archipelago/src/core.rs#L222-L261
[fsw-dl]: https://github.com/fswap/from-software-archipelago-clients/blob/080e212022127aa3bcc5d960aa2cbbcb1eeeda59/crates/ds3-archipelago/src/core.rs#L440-L562
[fsw-goal]: https://github.com/fswap/from-software-archipelago-clients/blob/080e212022127aa3bcc5d960aa2cbbcb1eeeda59/crates/ds3-archipelago/src/core.rs#L564-L578
[fswap#34]: https://github.com/fswap/from-software-archipelago-clients/issues/34
[aprs]: https://github.com/ryanisaacg/archipelago_rs/tree/3bc78ace537468c2e8b8e7ea56d8616a4a3a74be
[aprs-ri]: https://github.com/ryanisaacg/archipelago_rs/blob/3bc78ace537468c2e8b8e7ea56d8616a4a3a74be/src/client.rs#L902-L937
[mcn]: https://github.com/ArchipelagoMW/Archipelago.MultiClient.Net/tree/0c57591db30f2497b0b4fef87164aa2bbe2e51b2
[mcn-rih]: https://github.com/ArchipelagoMW/Archipelago.MultiClient.Net/blob/0c57591db30f2497b0b4fef87164aa2bbe2e51b2/Archipelago.MultiClient.Net/Helpers/ReceivedItemsHelper.cs#L150-L161
[mcn#43]: https://github.com/ArchipelagoMW/Archipelago.MultiClient.Net/issues/43
[mcn#46]: https://github.com/ArchipelagoMW/Archipelago.MultiClient.Net/issues/46
[mcn#86]: https://github.com/ArchipelagoMW/Archipelago.MultiClient.Net/issues/86
[mcn#120]: https://github.com/ArchipelagoMW/Archipelago.MultiClient.Net/issues/120
[mcn#132]: https://github.com/ArchipelagoMW/Archipelago.MultiClient.Net/issues/132
[mcn#150]: https://github.com/ArchipelagoMW/Archipelago.MultiClient.Net/issues/150
[ixws]: https://github.com/machinezone/IXWebSocket/tree/270cd2098772c61d135de0e8e6c99b66055bab33
[ix-mbed]: https://github.com/machinezone/IXWebSocket/blob/270cd2098772c61d135de0e8e6c99b66055bab33/ixwebsocket/IXSocketMbedTLS.cpp#L55-L110
[ix-pmd]: https://github.com/machinezone/IXWebSocket/blob/270cd2098772c61d135de0e8e6c99b66055bab33/ixwebsocket/IXWebSocketPerMessageDeflateOptions.cpp
[winhttp]: https://learn.microsoft.com/en-us/windows/win32/api/winhttp/nf-winhttp-winhttpwebsocketcompleteupgrade
[lhc965]: https://github.com/microsoft/libHttpClient/pull/965
[curlws]: https://curl.se/docs/websocket.html
