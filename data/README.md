# Shared game data

Run `task shared-data` from the repository root. It validates `catalog.json` and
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
    Collins, so his check and the completion event need it only with `oliver_seal`. Every
    other preview location has an empty rule. A sequence break never satisfies a rule.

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
    the ground placements (both Awake pickups, and the Coin where `extra_pickups` enables it)
    by their game keys in a generated room (#79, #109).
*   **Apworld (#77)** packages `world.json` as a resource. Give the starting region its active
    locations and create one item receipt in the pool per active location using its
    `vanilla_item`. Each enabled feature item then takes the place of one filler receipt
    (Awake MJ018), so the pool stays as large as the active checks. This preview yields four
    checks and four items by default, five of each with `extra_pickups`. The two Awake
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
  "data_version": 2,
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

## Offline Underground catalog (#124)

**Generation tests only.** The mod and normal packages still use data version 2.
Never deploy the test world to players or reuse its seed with a preview save.
From the repository root, keep the test outputs together under `build/underground/`.

```sh
task shared-data -- --underground
python3 -E -s apworld/package.py --underground
python3 -E -s poptracker/package.py --public \
  --projection build/underground/tracker.json --output build/underground/checks.zip
```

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

In the test world, the Den of the Dead map is progression. The world ends at Oliver,
so there is no Depths region or access rule for the map here. The Regen Extension Factor
is useful under the [ungated Regeneration rule](../docs/scope.md#regen-logic).
Queen Iron and Blood Veils are useful, as are weapons. Awake MJ018 stays the filler the
Seal replaces. To test the expanded archive in a dedicated [framework checkout](../apworld/README.md#build-and-test),
install it alone under `custom_worlds/` and run
`CODE_VEIN_TEST_UNDERGROUND=1 task -d apworld test`. Without this test flag the suite
expects the preview archive.

### Expanded C++ tables

With `--underground` the generator writes `underground_data.h` in place of `shared_data.h`.
Its namespace, `cvap::underground_data`, and include guard differ from the client's, so a
translation unit can include both. It declares the same constants, enums and row types as
`cvap::shared_data`, with data version 3, the three new item kinds, 25 items and 34 locations.
`kLocationsByGameKey` lists `kLocations` indices in game key order. `FindLocation(game_key)`
binary-searches it and returns null for a key outside the catalog. Each mode deletes the other
mode's header from its output folder if this generator wrote it. A folder from before the
rename loses its expanded `shared_data.h`, and other files stay. Generate the header in CMake
with `cvap_generate_shared_data(<directory> UNDERGROUND)` and include it as
`<folder>/underground_data.h`. Only `tests/underground_data_test.cc` includes it. Use it only in
development builds, for a runtime preflight or index. Nothing may grant, report or suppress a
placement from it until the mod supports eligibility and suppression for the expanded set (#124).

The opt-in tracker uses Checks Only. Existing landmarks keep their labels. For a new
check, the text after ` - ` in its catalog name identifies the place. Pending map
calibration, the packager refuses the map variant rather than inventing coordinates.
