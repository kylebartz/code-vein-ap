# Underground preview shared data

The [catalog contract](../data/README.md) defines the shared identities and generator outputs
for the three consumers. #73 used the #9 live journal evidence on Steam 1.53.93354 and checked
the corresponding article paths against the #72 census. See [checks-rcu.md](checks-rcu.md)
for the actor names and vanilla counts, [pickups.md](pickups.md) for the two Awake MJ018
events, and [locations.md](locations.md) for the census method.

`St02_Underpass_GameBP.BP_FieldTriggerItem_Add4` and
`St02_Underpass_GameBP.FieldTrigger_Item_UC4` both give the same article. The latter can leave
the already-set article flag unchanged. Each commits a separate placement hold record.
Preview data assigns one check to each placement and one item ID to the shared article.
The first chest uses `St02_Underpass_GameBP.BP_ItemBox2_1139`, Oliver uses `Boss_St02`,
and the optional coin uses `St02_Underpass_GameBP.FieldTrigger_Item_C11_12`.

Offline tests drive the generator CLI, including reordered inputs, duplicate keys,
invalid IDs and references, and the two separate Awake representations. Preview access rules leave
every active check reachable from the starting region, except Oliver with `oliver_seal`
([below](#olivers-seal-120)). The [static story audit](story-order.md)
records the area and the post-boss transition separately. The [packaged world](../apworld/README.md)
was verified with Archipelago 0.6.7. The world framework reached every active check from an
empty inventory in both option states. Sweeping the local Oliver event satisfied completion
while leaving Oliver’s numbered reward check in the randomized pool. The release generator
produced four checks solo and nine across two Code Vein players with different option values
(#77). In-game behavior and parity across consumers remain with #79.

## Oliver's Seal (#120)

Data version 2 adds Seal: Oliver Collins (610004, kind `seal`, no article) and the
`oliver_seal` setting. The mod's gate keeps Oliver's arena closed until the Seal arrives (#121);
a retry after a loss with the Seal was won in the game, but the setting stays off by default
until the arena is proved closed while the Seal is missing after a cold Continue and a loss, and
on its other approaches.
Oliver's rule requires the Seal, and a requirement on an item whose feature is off is dropped,
so the ungated rule is the earlier empty one. The pool gives the Seal one Awake MJ018's place.
Verified offline on 2026-12-28 with Archipelago 0.6.8 (54803be) in an isolated headless
checkout (`Build APWorlds -- --skip_open_folder`, no desktop session, stub openers, none
called):

*   **World tests.** 45 framework tests on the installed archive in five option sets (default,
    extra pickups, vanilla partner, Seal, Seal with extra pickups): the active checks and a pool
    as large as them, Oliver and the completion event blocked without the Seal and open with it,
    with or without the ordinary rewards, and a fill that never puts the Seal at Oliver.
*   **Generation.** Over 20 seeds each, a gated solo room, a two-slot room with one gated and
    one ungated player with extra pickups, and a two-slot room with both gated kept every pool
    as large as its checks, put exactly one Seal per gated player, gave the expected slot data,
    and never put a player's Seal at their own Oliver. A Seal at the other player's Oliver
    occurred, as it should; that Oliver needs no Seal of the first player.
*   **Ungated rooms.** Rooms a–d of `tools/ap_generated_room.py` (seeds 79012, 79003, 113005,
    113002), generated with main's apworld (bc9c6ab) and with data version 2, have identical
    placements and identical `.archipelago` seed names. Their slot data differs only in
    `data_version` (1 to 2) and the added `oliver_seal: false`. A data version 1 room is
    rejected by the new mod and tracker ([contract](../data/README.md#data-version-2)).
    `Generate.py` draws the seed name right after seeding the generator from `--seed`, before
    it reads player files, so a seed name doesn't identify a room's settings.

The mod never grants the Seal into inventory. Delivery reports it applied, or found, as the
pinned library's specification (game-mod-libs 5aa6765, Part 1, "Handing items to the game"
and "Own-world items at pickup") defines: Received(k) is exact, the binding (N, holds,
pickups) is stored with the save and rolls back with it. `ap::OliverSealReceived` reads it
from the binding and `ReceivedItems()`. The [client tests](../tests/ap/generated_test.cc)
drive the library's real tracker and an offline `Client` loading the encoded binding with the
item list cache: an applied Seal survives the reload, an older save, a held Seal and a foreign
cache give none, and a Found Seal counts both before its server entry and after the library
absorbs that entry. A runtime test gives a generated room's Seal with no game grant and no
hold. Requiring both an applied receipt and a Found pickup (`&&` for `||` in the query)
failed the applied and the Found checks, before and after the reload; holding the Seal as
unknown failed the runtime test.
The tracker uses the same rule ([PopTracker](poptracker.md#oliver-seal-120)). The mod's gate in
the game is #121's ([bosses.md](bosses.md#oliver-the-seal-gate-in-the-game-121)).

Each new test was seen failing once, with a focused mutation, then restored and passing:

| Mutation | Failed |
|---|---|
| `_access_rule` keeps the Seal requirement with `oliver_seal` off | the three ungated world classes: the pool and reachability, the Seal rule, the fill and the completion event; `test_all_state_can_reach_everything` and `test_fill` in two of them |
| `create_items` adds no Seal and keeps both Awake receipts | both gated classes: the pool, the fill test (no Seal placed), `test_all_state_can_reach_everything`, `test_fill` |
| every rule is empty | both gated classes: the pool and reachability, the Seal rule |
| the five new generator checks removed together | the six new rejection tests in `tools/test_shared_data.py` |
| `OliverSeal` reads `extra_pickups` | the `true` case of the OliverSeal test (`generated_test.cc:188`); the missing-key case still read empty, as `SlotCompatible` already refuses it |

The world mutants were copies of `apworld/codevein` built into their own archives in the
isolated Archipelago 0.6.8 checkout and tested with the repository's world tests; no room was
generated.

## Expanded Underground generation (#124)

The mod's `GroundSet` can address bit 33 for the last of 34 placements. The five
active placements keep their bit numbers. The host checks a block's size on reload,
so `PickupForBinding` still requests a single byte for the version 2 key. The
fake-host test in `tests/ap/runtime_test.cc` checks that changing the byte between
loads changes the pending report. Widening it in place lost a pending UC4 check.

`PendingPickups` reads those five bits only from that byte. When the generated
catalog reports more placements, a separate 64-bit host block
(`cvap.generated-pickup.binding.v3.<save>`) holds only the additional bits.
A write preserves extra placements outside the build's mask. The preview and
delivery rig request only the original block. Both blocks last for the process,
with local fallback until unload if the host provides no storage.

A portable test switches views over the same storage, changes the low byte from
UC4 to Coin and clears the last of 34 placements independently. Keeping only the
byte lost both additional checks. Since activation (below) a fake-host reload test sends
two chests opened offline, bit 33 among them, once from that block; the real host's reload is
still unexercised.

The [catalog](../data/README.md#underground-catalog-124) produced 25 item
definitions including the Seal and 34 distinct checks. `tools/test_shared_data.py` compares
the placements against the [Steam journal](checks-rcu.md#underground-catalog-124) and the
preview identities against the unchanged base. A C++23 compile of the generated header checked
the counts, exit map, veil and Chemical Light bundle. The header has a game key index.
`tests/shared_data_test.cc` (then `underground_data_test.cc`) checks it in the native and cross
builds beside the preview header. The lookup finds all 34 game keys
with the IDs `data/catalog.json` and `data/underground.json` give, and the index orders exactly
those rows. Boss_St02 is Oliver and UC5 gives the map. A key outside the catalog is not found.
The check failed against a generator that skipped the key comparison, and against one that
swapped two rows' keys. Default generation produced byte-identical
preview tables for all three consumers. The shared item classifier changed the Python
source in both archives. Installed separately in Archipelago 0.6.8, each passed 50
framework tests. The preview kept its item classifications. In the expanded pool the
Den of the Dead map is progression. Queen Iron, the Regen Extension Factor and both
Blood Veils are useful. Before the correction all five were filler. The world has
neither a Depths route nor Regeneration thresholds. The map flag does not gate Oliver.

On 2026-12-30, Archipelago 0.6.8 (54803be) generated the following rooms in a private
headless checkout with the opt-in archive installed under `custom_worlds/`. Use one YAML
per slot, ordered by filename, with `partner: none`. Compare each generated slot's location
IDs, feature flags and receipts by recipient against the active catalog, including amounts of
each distinct item. All six rooms matched. Each gated slot received one Seal and four Awake
copies. No Seal was at its own Oliver or either of its own exit-side checks. Repeating the six
seeds with the preview package produced four or five checks per slot. Both runs checked
classification flags in the generated placements against the expected item IDs.

| Generator seed | Slot 1 options | Slot 2 options | Active checks by slot |
|---|---|---|---|
| 124000 | neither | — | 33 |
| 124001 | Seal | — | 33 |
| 124002 | extra | — | 34 |
| 124003 | extra and Seal | — | 34 |
| 124004 | Seal | extra | 33, 34 |
| 124005 | extra and Seal | Seal | 34, 33 |

The Checks Only ZIP passed the Lua callback tests with both settings toggled independently.
These cover hidden, reachable, blocked and cleared states, Seal delivery, reconnection to
a fully cleared snapshot and unknown access with a preview room. No live room or PopTracker
window was used.

### Activation (#124, wave 38)

On 2026-12-31 the 34-check catalog became what the mod, the apworld and the tracker build by
default (data version 3); the five-check preview is a test fixture behind `--preview`
([data/README.md](../data/README.md#five-check-preview-fixture)). Portable evidence only, from
the worktree's native build (GCC 16, ASan and UBSan); nothing ran in the game.

*   **Placements.** `ap::Ground` is a bit number: the five preview placements keep bits 0–4, the
    other 29 take bits 5–33 in check ID order, derived from the generated table at compile time
    (`src/ap/generated.cc`), which also checks that the 27 ground items fill `cv::kMaxGroundRules`
    and `cv::kMaxCollectedPlacements` and the six chests `cv::ChestRules`. Each tick publishes 27
    ground rules and six chest rules (before: three and one); the hide set covers the 27 ground
    items, chests stay openable as before.
*   **Tests.** `tests/ap/generated_test.cc` matches each of the 33 actors in the
    [journal table](checks-rcu.md#ground-items-and-chests) by its level and actor (UC5 on
    `St02_St05_GameBP`) to its own check ID and a distinct bit, rejects UC5's actor on the
    Underground's level, and gives the bundles (Regen Inducer ×5, Dagger ×5, Chemical Light ×10,
    Venom Cartridge ×3), the map, both veils and a weapon as one receipt each.
    `tests/ap/delivery_test.cc`: with the Coin off and on, a 34-check room replaces all 27 ground
    awards (the Coin only when on) and all six chests, reports a new consumable (C12), the map
    on its own level (UC5) and a veil chest once each, and replays nothing after a hot reload
    and reconnect; two chests opened offline wait in the extra block and are sent once from the
    log after a hot reload; a data version 2 room, with the Seal setting off and on, is refused:
    one Connect, no grant, no check sent, the save record unchanged. The existing rig, Coin,
    Seal-gate, chest, Oliver and remote-collect tests pass with the six-chest table.
*   **Red.** With `src/ap/` reverted to `4787c28` and the new tests kept, ten cases failed: the
    four new placement cases and the six chest cases whose helper now expects every chest slot.
    With `SlotCompatible` not checking `data_version`, the version 2 refusal failed.
*   **Generation.** In a private copy of an Archipelago 0.6.7 source checkout (`debe4cf`,
    Python 3.13) the default archive passed the 50 framework tests (both settings, Seal and
    vanilla partner), and the `--preview` archive passed them with `CODE_VEIN_TEST_PREVIEW=1`.
    The preview archive against the default oracle failed 10.
*   **Tracker.** `poptracker/tests/test_pack.py` (13) and `tools/` (181) passed: the default pack
    is Checks Only even without `--public`, five markers kept and 29 without one, `--maps`
    refused while a check lacks a marker; the preview fixture keeps both variants.

Gaps before adopting this in played seeds are listed under [Open](checks-rcu.md#open).
