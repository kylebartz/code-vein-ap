"""Validate the versioned Code Vein catalog and generate its consumer tables."""

import argparse
import json
from pathlib import Path
import re
import sys

_ROOT = Path(__file__).resolve().parents[1]
_ID_RANGES = {"items": range(610000, 611000), "locations": range(611000, 612000)}
_ITEM_FIELDS = dict(
    id=int,
    key=str,
    name=str,
    kind=str,
    group=str,
    article=(str, type(None)),
    count=int,
    unique=bool,
    feature=(str, type(None)),
)
# Item kinds; a seal is mod state (docs/scope.md, "What is randomized"), with no article.
_ITEM_KINDS = ("material", "weapon", "valuable", "seal")
_UNDERGROUND_KINDS = ("consumable", "map", "veil")
_LOCATION_FIELDS = dict(
    id=int,
    key=str,
    name=str,
    kind=str,
    region=str,
    game_key=str,
    vanilla_item=int,
    vanilla_count=int,
    feature=(str, type(None)),
    flags=list,
    requires=dict,
)
_KEY = re.compile(r"[a-z][a-z0-9_]*")
_SYMBOL = r"[A-Za-z][A-Za-z0-9_]*"
_FLAG_GROUPS = {"missable": "Missable", "depths": "Depths", "shop": "Shops"}


def _require(condition, message):
    if not condition:
        raise ValueError(message)


def _object(pairs):
    result = {}
    for key, value in pairs:
        _require(key not in result, f"duplicate JSON member {key}")
        result[key] = value
    return result


def _fields(row, fields, label):
    _require(isinstance(row, dict) and row.keys() == fields.keys(), f"{label}: invalid fields")
    for key, allowed in fields.items():
        types = allowed if isinstance(allowed, tuple) else (allowed,)
        value = row[key]
        _require(isinstance(value, types), f"{label}: invalid {key}")
        _require(int not in types or not isinstance(value, bool), f"{label}: invalid {key}")
        if isinstance(row[key], str):
            _label(row[key], f"{label}.{key}")


def _label(value, label):
    _require(
        value and value == value.strip() and value.isprintable(),
        f"{label}: expected nonempty printable text without outer whitespace",
    )


def _rows(rows, fields, label, unique):
    seen = {field: set() for field in unique}
    for row in rows:
        _fields(row, fields, label)
        _require(_KEY.fullmatch(row["key"]), f"{label}: invalid key")
        for field, values in seen.items():
            value = row[field]
            if value is None:
                continue  # a seal's absent article
            normalized = value.casefold() if isinstance(value, str) else value
            _require(normalized not in values, f"{label}: duplicate {field} {value}")
            values.add(normalized)


def _count(count, label):
    _require(
        isinstance(count, int) and not isinstance(count, bool) and 1 <= count <= 2147483647,
        f"{label}: invalid count",
    )


def _items(catalog, kinds):
    vanilla = {row["vanilla_item"] for row in catalog["locations"]}
    for row in catalog["items"]:
        label = row["key"]
        _count(row["count"], label)
        _require(not row["unique"] or row["count"] == 1, f"{label}: unique grant count must be 1")
        _require(row["group"] in catalog["groups"], f"{label}: unknown group")
        _require(row["kind"] in kinds, f"{label}: unknown item kind")
        if row["kind"] == "seal":
            _require(row["article"] is None and row["unique"], f"{label}: a seal is unique state")
        else:
            _require(
                isinstance(row["article"], str)
                and re.fullmatch(
                    r"CodeVein/Content/(?:[A-Za-z0-9_]+/)+[A-Za-z0-9_]+", row["article"]
                ),
                f"{label}: invalid article path",
            )
        # A feature item joins the pool only with its feature, never as a vanilla reward.
        _require(
            row["feature"] is None
            or (row["feature"] in catalog["features"] and row["id"] not in vanilla),
            f"{label}: invalid feature",
        )


def _locations(catalog):
    items = {row["id"] for row in catalog["items"]}
    rule_items = {str(code) for code in items}
    regions = {row["key"] for row in catalog["regions"]}
    for row in catalog["locations"]:
        label = row["key"]
        kind = row["kind"]
        _require(kind in ("ground", "chest", "boss"), f"{label}: unknown location kind")
        pattern = _SYMBOL if kind == "boss" else rf"{_SYMBOL}\.{_SYMBOL}"
        _require(re.fullmatch(pattern, row["game_key"]), f"{label}: invalid game_key")
        _require(row["region"] in regions, f"{label}: unknown region")
        _require(row["vanilla_item"] in items, f"{label}: unknown item")
        _count(row["vanilla_count"], label)
        _require(
            row["feature"] is None or row["feature"] in catalog["features"],
            f"{label}: unknown feature",
        )
        flags = row["flags"]
        _require(
            all(flag in ("missable", "depths", "dlc", "shop") for flag in flags)
            and len(flags) == len(set(flags)),
            f"{label}: invalid flags",
        )
        for item, count in row["requires"].items():
            _require(item in rule_items, f"{label}: unknown requirement item")
            _count(count, label)

    goal = next(
        (row for row in catalog["locations"] if row["id"] == catalog["goal_location"]), None
    )
    _require(
        goal and goal["kind"] == "boss" and goal["feature"] is None,
        "goal_location must refer to an always-active boss",
    )


def _validate(catalog, kinds=_ITEM_KINDS):
    _fields(
        catalog,
        dict(
            schema_version=int,
            data_version=int,
            goal_location=int,
            features=dict,
            regions=list,
            groups=dict,
            items=list,
            locations=list,
        ),
        "catalog",
    )
    _require(catalog["schema_version"] == 2, "unsupported schema_version")
    _count(catalog["data_version"], "data_version")

    for key, default in catalog["features"].items():
        _require(_KEY.fullmatch(key) and isinstance(default, bool), f"invalid feature {key}")
    group_names = set()
    for key, name in catalog["groups"].items():
        _require(_KEY.fullmatch(key) and isinstance(name, str), f"invalid group {key}")
        _label(name, key)
        _require(name.casefold() not in group_names, f"duplicate group name {name}")
        group_names.add(name.casefold())
    _rows(catalog["regions"], dict(key=str, name=str), "regions", ("key", "name"))
    reserved_groups = {"Boss Rewards", *_FLAG_GROUPS.values()}
    for region in catalog["regions"]:
        _require(region["name"] not in reserved_groups, "region name collides with location group")
    _rows(catalog["items"], _ITEM_FIELDS, "items", ("id", "key", "name", "article"))
    # Both are PopTracker codes (data/README.md).
    for key in (row["key"] for row in catalog["items"]):
        _require(key not in catalog["features"], f"{key}: item key is a feature")
    _rows(catalog["locations"], _LOCATION_FIELDS, "locations", ("id", "key", "name", "game_key"))
    for table, allowed in _ID_RANGES.items():
        for row in catalog[table]:
            code = row["id"]
            _require(code in allowed, f"{table} ID range: {code}")
    _items(catalog, kinds)
    _locations(catalog)


def _location_groups(catalog):
    regions = {row["key"]: row["name"] for row in catalog["regions"]}
    groups = {}
    for row in catalog["locations"]:
        names = [regions[row["region"]]]
        if row["kind"] == "boss":
            names.append("Boss Rewards")
        names.extend(_FLAG_GROUPS[flag] for flag in row["flags"] if flag in _FLAG_GROUPS)
        for name in names:
            groups.setdefault(name, []).append(row["id"])
    return groups


def _tracker(catalog):
    return {
        **catalog,
        "items": [
            {
                key: row[key]
                for key in ("id", "key", "name", "kind", "group", "count", "unique", "feature")
            }
            for row in catalog["items"]
        ],
        "locations": [
            {
                key: row[key]
                for key in ("id", "key", "name", "kind", "region", "feature", "flags", "requires")
            }
            for row in catalog["locations"]
        ],
    }


def _game_key_index(catalog):
    """A lookup by game key for the expanded tables: indices into kLocations, sorted by key."""
    order = sorted(
        range(len(catalog["locations"])), key=lambda i: catalog["locations"][i]["game_key"]
    )
    entries = "\n".join(f"    {index}," for index in order)
    return f"""
// kLocations' indices ordered by game key, for a binary search by `level.actor` or boss symbol.
inline constexpr std::array<std::size_t, {len(order)}> kLocationsByGameKey{{{{
{entries}
}}}};

static_assert(std::ranges::is_sorted(kLocationsByGameKey, {{}}, [](std::size_t index) {{
  return kLocations[index].game_key;
}}));
static_assert(std::ranges::adjacent_find(kLocationsByGameKey, {{}}, [](std::size_t index) {{
                return kLocations[index].game_key;
              }}) == kLocationsByGameKey.end());

// The location whose catalog game key is `game_key`, or null.
constexpr const Location* FindLocation(std::string_view game_key) {{
  const auto found = std::ranges::lower_bound(kLocationsByGameKey, game_key, {{}},
                                              [](std::size_t index) {{
                                                return kLocations[index].game_key;
                                              }});
  if (found == kLocationsByGameKey.end() || kLocations[*found].game_key != game_key) {{
    return nullptr;
  }}
  return &kLocations[*found];
}}
"""


def _header(catalog, kinds, underground=False):
    item_kinds = ", ".join("k" + kind.title() for kind in kinds)
    items = "\n".join(
        f"""    Item{{{row["id"]}, ItemKind::k{row["kind"].title()},
         "{row["article"] or ""}",
         {row["count"]}, {str(row["unique"]).lower()}}},"""
        for row in catalog["items"]
    )
    locations = "\n".join(
        f"""    Location{{{row["id"]}, "{row["game_key"]}",
             LocationKind::k{row["kind"].title()},
             {row["vanilla_item"]}, {row["vanilla_count"]}}},"""
        for row in catalog["locations"]
    )
    goal = next(row for row in catalog["locations"] if row["id"] == catalog["goal_location"])
    features = "\n".join(f'    "{name}",' for name in sorted(catalog["features"]))
    name = "underground_data" if underground else "shared_data"
    guard = name.upper() + "_H_"
    index = _game_key_index(catalog) if underground else ""
    includes = "#include <cstddef>\n" if underground else ""
    note = (
        "\n// The offline #124 tables (data/README.md): never in place of cvap::shared_data."
        if underground
        else ""
    )
    return f"""// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Generated by tools/shared_data.py.{note}
#ifndef {guard}
#define {guard}

#include <algorithm>
#include <array>
{includes}#include <cstdint>
#include <string_view>

namespace cvap::{name} {{

inline constexpr std::int32_t kSchemaVersion = {catalog["schema_version"]};
inline constexpr std::int32_t kDataVersion = {catalog["data_version"]};
// The slot data's `goal`: the key of the goal location (data/README.md).
inline constexpr std::string_view kGoal = "{goal["key"]}";
// The goal location's ID (`goal_location`).
inline constexpr std::int32_t kGoalLocation = {goal["id"]};
// The boolean settings slot data must give explicitly, sorted.
inline constexpr std::array<std::string_view, {len(catalog["features"])}> kFeatures{{{{
{features}
}}}};

// A seal is mod state: the save's receipts say whether it has one (data/README.md).
enum class ItemKind {{ {item_kinds} }};

struct Item {{
  std::int32_t id;
  ItemKind kind;
  std::string_view article;  // empty for a seal
  std::int32_t count;
  bool unique;
}};

enum class LocationKind {{ kGround, kChest, kBoss }};

struct Location {{
  std::int32_t id;
  std::string_view game_key;
  LocationKind kind;
  std::int32_t vanilla_item;
  std::int32_t vanilla_count;
}};

inline constexpr std::array<Item, {len(catalog["items"])}> kItems{{{{
{items}
}}}};

inline constexpr std::array<Location, {len(catalog["locations"])}> kLocations{{{{
{locations}
}}}};

static_assert(std::ranges::is_sorted(kItems, {{}}, &Item::id));
static_assert(std::ranges::adjacent_find(kItems, {{}}, &Item::id) == kItems.end());
static_assert(std::ranges::is_sorted(kLocations, {{}}, &Location::id));
static_assert(std::ranges::adjacent_find(kLocations, {{}}, &Location::id) == kLocations.end());
{index}
}}  // namespace cvap::{name}

#endif  // {guard}
"""


def _expand_underground(catalog, source):
    """Add #124 placements without duplicating the preview or changing an existing identity."""
    extension = json.loads(
        (source / "underground.json").read_text(encoding="utf-8"), object_pairs_hook=_object
    )
    _fields(
        extension,
        dict(base_data_version=int, data_version=int, groups=dict, items=list, locations=list),
        "underground",
    )
    _require(extension["base_data_version"] == catalog["data_version"], "wrong base version")
    _require(extension["data_version"] > catalog["data_version"], "data_version must increase")
    _require(not (extension["groups"].keys() & catalog["groups"].keys()), "duplicate group")
    catalog["data_version"] = extension["data_version"]
    catalog["groups"].update(extension["groups"])
    for table in _ID_RANGES:
        catalog[table].extend(extension[table])


def _generate(source, output, underground):
    catalog = json.loads(
        (source / "catalog.json").read_text(encoding="utf-8"), object_pairs_hook=_object
    )
    _validate(catalog)
    kinds = _ITEM_KINDS
    if underground:
        _expand_underground(catalog, source)
        kinds += _UNDERGROUND_KINDS
        _validate(catalog, kinds)
        # The world adds exactly one receipt per active location, even for bundles.
        counts = {item["id"]: item["count"] for item in catalog["items"]}
        for row in catalog["locations"]:
            key = row["key"]
            _require(
                row["vanilla_count"] == counts[row["vanilla_item"]],
                f"{key}: vanilla count does not match grant",
            )

    for table in _ID_RANGES:
        catalog[table].sort(key=lambda row: row["id"])
    catalog["regions"].sort(key=lambda row: row["key"])
    for row in catalog["locations"]:
        row["flags"].sort()

    world = {**catalog, "location_groups": _location_groups(catalog)}
    artifacts = {
        ("underground_data.h" if underground else "shared_data.h"): _header(
            catalog, kinds, underground
        ),
        "world.json": json.dumps(world, indent=2, sort_keys=True) + "\n",
        "tracker.json": json.dumps(_tracker(catalog), indent=2, sort_keys=True) + "\n",
    }
    output.mkdir(parents=True, exist_ok=True)
    for filename, contents in artifacts.items():
        (output / filename).write_text(contents, encoding="utf-8", newline="\n")


def main():
    """Generate all three projections or fail with a validation diagnostic."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, default=_ROOT / "data")
    parser.add_argument("--output", type=Path)
    parser.add_argument(
        "--underground",
        action="store_true",
        help="project all 34 positions for offline checks only (default output build/underground)",
    )
    args = parser.parse_args()
    try:
        folder = "underground" if args.underground else "shared-data"
        _generate(args.data, args.output or _ROOT / "build" / folder, args.underground)
    except (ValueError, OSError) as error:
        print(f"Shared data: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
