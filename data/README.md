# Shared game data

Run `task shared-data` from the repository root. It validates `catalog.json` and
`underground.json`, merges them into the 34-check Underground catalog (data version 3) and
writes three UTF-8 files with LF line endings into `build/shared-data/`. The generator requires
Python 3.11+ and the standard library. Use `task shared-data -- --output <directory>` for a
packaging build. Consume the artifacts only after the command succeeds.

## Catalog schema 2

The catalog is curated JSON. The generator enforces the field sets, types and references.
String keys use lower-case letters, digits and underscores and start with a letter. IDs are
integers. Counts are positive signed 32-bit integers. Internal keys identify rows independently
of display names. Location display names follow `<area>: <vanilla item> - <where>`.
`RCU` abbreviates Ruined City Underground. The Awake descriptions use the two placed actor
suffixes for now.

| Table or field | Meaning |
|---|---|
| `schema_version` | Shape and interpretation of the generated data. Consumers must support this version. |
| `data_version` | Revision of the shared game data. Increase it for any semantic catalog change. |
| `regions` | Region keys and canonical display names. The preview has Underground as the starting region. |
| `groups` | Item group keys mapped to display names. |
| `features` | Boolean option names mapped to defaults. No feature name is also an item key: both are tracker codes. |
| `goal_location` | Numeric ID of an always-active boss location. |

Each item has `id`, `key`, `name`, `kind` (`material`, `weapon`, `valuable`, `seal`), `group`,
`article`, `count` (game units granted per receipt), `unique` (one owned copy) and `feature`.
The article is the full census asset path. The four article items can grant more than one copy
over multiple receipts. A `seal` is mod state (docs/scope.md, "What is randomized"): its
article is null, it is unique, and the save has it once it has received it. `feature` is null,
or names the boolean setting that puts the item in the pool. Such an item is never a location's
vanilla reward. Seal: Oliver Collins (610004) is the preview's one, under `oliver_seal`.

Each location has `id`, `key`, `name`, `kind` (`ground`, `chest`, `boss`), `region`,
`game_key`, `vanilla_item`, `vanilla_count`, `flags`, `feature` and `requires`.

*   Ground and chest keys use `LevelPackage.ActorName`. Boss keys are defeat symbols.
    The Awake pair shares an article and count but has two placement keys and two check IDs.
*   Vanilla reward fields identify the article via its item ID and the quantity given by the game.
*   Flags are a set of tags drawn from `missable`, `depths`, `dlc` and `shop`.
*   `feature` is null for an always-active check, or names the boolean setting that enables it.
*   `requires` is an AND of minimum receipt counts keyed by decimal item ID strings. An empty
    object is reachable once the region is reachable. A requirement on an item whose feature
    is off is dropped, as that item is not in the seed. Oliver requires one Seal: Oliver
    Collins, so his check and the completion event need it only with `oliver_seal`. The two
    exit-side pickups UC5 and UC7 need it too ([Underground catalog](#underground-catalog-124));
    every other location has an empty rule. A sequence break never satisfies a rule.

## ID allocation

Assign IDs directly in `catalog.json`. Items use 610000–610999 and locations use
611000–611999. The #19 fixture uses its own 590xxx and 591xxx IDs. Keep IDs stable when
renaming or reordering entries. The generator checks ranges and rejects duplicate IDs and
keys within each table. Review ID changes in the catalog diff.

## Consumer artifacts

*   **Client mod** includes `shared_data.h`. The `cvap::shared_data` namespace exposes
    both versions and `constexpr` item and location tables sorted by ID for binary search.
    Location rows carry kind, game key and vanilla reward. Item rows carry kind, article
    (empty for a seal), grant count and uniqueness. A received seal changes nothing in the
    game: delivery reports it applied (or found), and the library's binding then records it,
    rolling back with the save. `ap::OliverSealReceived` reads it from the binding and the
    client's `ReceivedItems()`: an applied receipt (Received(k): below N and not held), or a
    Found Seal in the binding's pickups before its server entry arrives. After a reload
    offline, the client's list comes from the library's item list cache. #121 enforces the
    gate. `kGoal` is the goal location's key and `kFeatures` the sorted
    feature names, for checking slot data against the contract below. The `ap/` layer
    generates the header at configure time. It gives receipts as their articles and reports
    every placement by its game key in a generated room (#79, #109, #124): the 27 ground
    items (the Coin only where `extra_pickups` enables it), the six chests and Oliver.
*   **Apworld (#77)** packages `world.json` as a resource. Give the starting region its active
    locations and create one item receipt in the pool per active location using its
    `vanilla_item`. Each enabled feature item then takes the place of one filler receipt
    (Awake MJ018), so the pool stays as large as the active checks. The catalog yields 33
    checks and 33 items by default, 34 of each with `extra_pickups`. The five Awake
    receipts occupy separate pool entries; with `oliver_seal` one of them is the Seal. Model
    completion as a local event for defeating Oliver at the same access rule as the Oliver
    check. Keep the numeric Oliver location in the pool of checks. The world projection adds
    `location_groups`, mapping group display names to sorted location IDs. Every location
    belongs to its region's group. Bosses also join Boss Rewards, and the missable, depths and
    shop flags map to Missable, Depths and Shops. Resolve IDs to canonical location names for
    YAML selection. Group membership describes the catalog, including optional checks.
*   **PopTracker (#78)** packages `tracker.json` and uses the stable row keys for tracker
    codes and the numeric IDs for server mappings. Region, flags, feature and rule fields
    match the world projection, and items carry `feature`. The tracker gets no vanilla
    associations or seed placements. Count only items that some location's `requires` names,
    by distinct receipt index, including repeated item IDs, and drop a requirement whose
    item's feature is off. Use the same feature and rule evaluation for manual tracking,
    and take checked state from the room on connect.

## Preview slot data contract for #77 and #78

The apworld and tracker exchange this seed metadata through Archipelago `slot_data`.

```json
{
  "slot_data_version": 1,
  "data_version": 3,
  "goal": "oliver",
  "features": {
    "extra_pickups": false,
    "oliver_seal": false
  },
  "partner": "none"
}
```

`slot_data_version` versions this interface independently of the catalog schema. Consumers
require supported slot and schema versions and an exact match to their packaged
`data_version`. Require explicit booleans for the packaged feature keys. A missing or
unsupported setting or rule means availability is unknown. `goal` names the catalog key
at `goal_location`. Access rules come from the packaged data and the features; there are no
other seed-selected logic requirements. If their representation changes, version the slot
contract. With extra pickups disabled, hide the Antique Coin check. With `oliver_seal`, Oliver
needs the Seal; without it, his rule is empty. Both default to false. The mod's gate keeps
Oliver's arena closed until the Seal arrives (#121), but `oliver_seal` stays off, short of
scope's default (on), until the game shows the arena closed without the Seal after a cold
Continue and a loss, and on its other approaches. A check
excluded from progression placement is still active and visible. Slot data carries no item
placements.

### Data version 2

Data version 2 added the Seal and `oliver_seal` (#120). The slot data's shape and version are
unchanged. A room generated with data version 1 is incompatible with this mod and tracker,
whatever its settings: the mod stays offline for it (`SlotCompatible`) and the tracker shows
every check unknown. There is no compatibility layer: generate the room again with the current
apworld. With `oliver_seal` off, the generator's placements for a given seed are unchanged:
rooms a–d of `tools/ap_generated_room.py` gave identical placements and identical seed names
with both data versions; only the slot data's `data_version` and `oliver_seal` differ.
`Generate.py` takes the seed name from `--seed` before reading options, so rooms with different
settings can share a seed name: keep each generated fixture in its own folder.

`partner` is the room's partner option (docs/scope.md, "Partner"): `"none"` (the default) or
`"vanilla"`. It is optional within slot data version 1. A room generated before the option has
no `partner` key and keeps the game's partner behaviour, as `vanilla` does. Any other value
leaves the partner unchanged, and the mod logs that it could not read the setting. The
tracker ignores the key.

### Data version 3

Data version 3 activated the 34-check Underground catalog (#124). The slot data's shape and
version are unchanged. A room generated with data version 2, the five-check preview, is
incompatible with this mod, apworld and tracker, whatever its settings: the mod refuses it
(`SlotCompatible`), stays offline for it, grants nothing, reports no check and leaves the
save's binding as it was; the tracker shows every check unknown. There is no migration:
generate a fresh room with the current apworld and play it with a fresh test character. A
character bound to a data version 2 room stays bound to that room's seed and slot. The binding
doesn't record the data version, so the mod can't tell a new room that reuses the old seed name
and slot (`Generate.py --seed`) from the old one: it would treat that room as the character's
own and report its pending checks and apply its receipts there. Never connect a character of a
data version 2 room to a new room, whatever its seed. The pending pickups the host keeps across a hot
reload keep their layout: the five preview placements stay in the version 2 byte, and the other
29 in the separate 64-bit block (research/shared-data.md, "Expanded Underground generation").

## Underground catalog (#124)

`underground.json` extends the reviewed preview with 29 locations (611005–611033)
and 20 items (610005–610024). The new item kinds are `consumable`, `map` and `veil`.
The base version must match. Additions share the preview's ID, key, article and name
namespaces. Group keys and display names must both stay distinct. The merged schema 2
tables carry data version 3.
The Coin is still optional, giving 33 active checks without it or 34 with it.
One check adds one receipt, even when the receipt grants a bundle. Each vanilla count
must match its item's grant count. Five placements use Awake MJ018. Enabling Oliver's
Seal replaces one copy and also restricts placement on two exit-side pickups pending
[route verification](../research/checks-rcu.md#underground-catalog-124).

The Den of the Dead map is progression. The world ends at Oliver,
so there is no Depths region or access rule for the map here. The Regen Extension Factor
is useful under the [ungated Regeneration rule](../docs/scope.md#regen-logic).
Queen Iron and Blood Veils are useful, as are weapons. Awake MJ018 stays the filler the
Seal replaces.

The C++ header has a game key index: `kLocationsByGameKey` lists `kLocations` indices in game
key order, and `FindLocation(game_key)` binary-searches it and returns null for a key outside the
catalog.

The tracker has Checks Only alone while any check lacks a calibrated map marker: the five
preview checks keep theirs (`poptracker/landmarks.json`), the other 29 have none, and
`--maps` is refused rather than guessing a position. For a new check, the text after ` - ` in
its catalog name identifies the place.

### Five-check preview fixture

`--preview` projects `catalog.json` alone, the five-check preview at data version 2, for tests
only; the mod refuses its rooms. It writes `preview_data.h` (namespace `cvap::preview_data`,
its own include guard) in place of `shared_data.h`, to `build/preview/` by default. Each mode
deletes the other mode's header from its output folder if this generator wrote it. In CMake,
`cvap_generate_shared_data(<directory> PREVIEW)` generates it; only `tests/preview_data_test.cc`
includes it. `apworld/package.py --preview` and `poptracker/package.py --preview` package it, the
latter with both variants, as all five checks are calibrated; `poptracker/tests/room.py` serves
its rooms. To run the [apworld framework tests](../apworld/README.md#build-and-test) on it,
install the `--preview` archive and set `CODE_VEIN_TEST_PREVIEW=1`.
