# Shared game data

Run `task shared-data` from the repository root. It validates `catalog.json` and
writes three UTF-8 files with LF line endings into `build/shared-data/`. The generator requires
Python 3.11+ and the standard library. Use `task shared-data -- --output <directory>` for a
packaging build. Consume the artifacts only after the command succeeds.

## Catalog schema 1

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
| `regions` | Region keys and canonical display names. Schema 1 previews Underground as the starting region. |
| `groups` | Item group keys mapped to display names. |
| `features` | Boolean option names mapped to defaults. |
| `goal_location` | Numeric ID of an always-active boss location. |

Each item has `id`, `key`, `name`, `kind` (`material`, `weapon`, `valuable`), `group`,
`article`, `count` (game units granted per receipt) and `unique` (one owned copy). The article
is the full census asset path. All four preview items can grant more than one copy over
multiple receipts.

Each location has `id`, `key`, `name`, `kind` (`ground`, `chest`, `boss`), `region`,
`game_key`, `vanilla_item`, `vanilla_count`, `flags`, `feature` and `requires`.

*   Ground and chest keys use `LevelPackage.ActorName`. Boss keys are defeat symbols.
    The Awake pair shares an article and count but has two placement keys and two check IDs.
*   Vanilla reward fields identify the article via its item ID and the quantity given by the game.
*   Flags are a set of tags drawn from `missable`, `depths`, `dlc` and `shop`.
*   `feature` is null for an always-active check, or names the boolean setting that enables it.
*   `requires` is an AND of minimum receipt counts keyed by decimal item ID strings. An empty
    object is reachable once the region is reachable. Every location in the preview has an
    empty rule. The rules express preview logic for #77 and #78.

## ID allocation

Assign IDs directly in `catalog.json`. Items use 610000–610999 and locations use
611000–611999. The #19 fixture uses its own 590xxx and 591xxx IDs. Keep IDs stable when
renaming or reordering entries. The generator checks ranges and rejects duplicate IDs and
keys within each table. Review ID changes in the catalog diff.

## Consumer artifacts

*   **Client mod** includes `shared_data.h`. The `cvap::shared_data` namespace exposes
    both versions and `constexpr` item and location tables sorted by ID for binary search.
    Location rows carry kind, game key and vanilla reward. Item rows carry article, grant
    count and uniqueness. `kGoal` is the goal location's key and `kFeatures` the sorted
    feature names, for checking slot data against the contract below. The `ap/` layer
    generates the header at configure time. It gives receipts as their articles and reports
    the ground placements (both Awake pickups, and the Coin where `extra_pickups` enables it)
    by their game keys in a generated room (#79, #109).
*   **Apworld (#77)** packages `world.json` as a resource. Give the starting region its active
    locations and create one item receipt in the pool per active location using its
    `vanilla_item`. This preview yields four checks and four items by default, five of each
    with `extra_pickups`. The two Awake receipts occupy separate pool entries. Model
    completion as a local event for defeating Oliver at the same access rule as the Oliver
    check. Keep the numeric Oliver location in the pool of checks. The world projection adds
    `location_groups`, mapping group display names to sorted location IDs. Every location
    belongs to its region's group. Bosses also join Boss Rewards, and the missable, depths and
    shop flags map to Missable, Depths and Shops. Resolve IDs to canonical location names for
    YAML selection. Group membership describes the catalog, including optional checks.
*   **PopTracker (#78)** packages `tracker.json` and uses the stable row keys for tracker
    codes and the numeric IDs for server mappings. Region, flags, feature and rule fields
    match the world projection. The tracker gets no vanilla associations or seed placements.
    Count only items that some location's `requires` names, by distinct receipt index,
    including repeated item IDs. Use the same feature and rule evaluation for manual tracking,
    and take checked state from the room on connect.

## Preview slot data contract for #77 and #78

The apworld and tracker exchange this seed metadata through Archipelago `slot_data`.

```json
{
  "slot_data_version": 1,
  "data_version": 1,
  "goal": "oliver",
  "features": {
    "extra_pickups": false
  },
  "partner": "none"
}
```

`slot_data_version` versions this interface independently of the catalog schema. Consumers
require supported slot and schema versions and an exact match to their packaged
`data_version`. Require explicit booleans for the packaged feature keys. A missing or
unsupported setting or rule means availability is unknown. `goal` names the catalog key
at `goal_location`. Schema 1 takes access rules from the packaged data and has no additional
seed-selected logic requirements. If their representation changes, version the slot contract.
With extra pickups disabled, hide the Antique Coin check. A check excluded from
progression placement is still active and visible. Slot data carries no item placements.

`partner` is the room's partner option (docs/scope.md, "Partner"): `"none"` (the default) or
`"vanilla"`. It is optional within slot data version 1. A room generated before the option has
no `partner` key and keeps the game's partner behaviour, as `vanilla` does. Any other value
leaves the partner unchanged, and the mod logs that it could not read the setting. The
tracker ignores the key.
