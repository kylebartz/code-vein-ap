# Local Archipelago delivery rig

Verified against Archipelago MultiServer 0.6.8
([54803be0](https://github.com/ArchipelagoMW/Archipelago/tree/54803be064fc7e80c4628777ed0b46a9390f255f))
on Linux with Python 3.13.18. The fixed multidata follows the server's format 3 loader and
embeds its own game data package. A built-in world's randomized placements would require choosing
a suitable seed and looking up checks before each scenario. The fixture gives #18 the same three
locations in the same two slots on every run.

The [client design input](archipelago-client.md#5-testing-strategy) calls for a real local server
and a scripted slot. The pinned
[game-mod-libs specification](https://github.com/kylebartz/game-mod-libs/blob/05ca3206ac2be5d16e9a17c051301acae2a435f7/archipelago/SPEC.md)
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

## Open

The #18 integration uses [the manual sequence](../tools/README.md#drive-delivery-for-18) to test the
mod with the library. Found offers use index −1 before their server receipt. Compare
the server's receipt sequence with the library's binding and the game's inventory
effects. Save persistence, consumption, held items and rollback need their own
game-side evidence. This run used the Python probe and exercised the server on Linux.
