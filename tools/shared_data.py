"""Validate the versioned Code Vein catalog and generate its consumer tables."""

import argparse
import json
from pathlib import Path
import re
import sys

_ROOT = Path(__file__).resolve().parents[1]
_ID_RANGES = {"items": range(610000, 611000), "locations": range(611000, 612000)}
_ITEM_FIELDS = dict(
    id=int, key=str, name=str, kind=str, group=str, article=str, count=int, unique=bool
)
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
            normalized = value.casefold() if isinstance(value, str) else value
            _require(normalized not in values, f"{label}: duplicate {field} {value}")
            values.add(normalized)


def _registered(table, rows, ledger):
    _rows(ledger, dict(id=int, key=str, retired=bool), table + " ledger", ("id", "key"))
    for entry in ledger:
        code = entry["id"]
        _require(code in _ID_RANGES[table], f"{table} ID range: {code}")
    registry = {entry["id"]: entry for entry in ledger}
    for row in rows:
        code = row["id"]
        _require(code in _ID_RANGES[table], f"{table} ID range: {code}")
        entry = registry.get(code)
        _require(entry and not entry["retired"], f"{table}: unregistered or retired ID {code}")
        _require(row["key"] == entry["key"], f"{table}: changed registered identity for {code}")
    _require(
        {row["id"] for row in rows}
        == {code for code, entry in registry.items() if not entry["retired"]},
        f"{table}: missing live ID; retire its ledger entry explicitly",
    )


def _count(count, label):
    _require(
        isinstance(count, int) and not isinstance(count, bool) and 1 <= count <= 2147483647,
        f"{label}: invalid count",
    )


def _items(catalog):
    for row in catalog["items"]:
        label = row["key"]
        _count(row["count"], label)
        _require(not row["unique"] or row["count"] == 1, f"{label}: unique grant count must be 1")
        _require(row["group"] in catalog["groups"], f"{label}: unknown group")
        _require(row["kind"] in ("material", "weapon", "valuable"), f"{label}: unknown item kind")
        _require(
            re.fullmatch(r"CodeVein/Content/(?:[A-Za-z0-9_]+/)+[A-Za-z0-9_]+", row["article"]),
            f"{label}: invalid article path",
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


def _validate(catalog, ledger):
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
    _require(catalog["schema_version"] == 1, "unsupported schema_version")
    _count(catalog["data_version"], "data_version")
    _fields(ledger, dict(items=list, locations=list), "ledger")

    for key, default in catalog["features"].items():
        _require(_KEY.fullmatch(key) and isinstance(default, bool), f"invalid feature {key}")
    for key, name in catalog["groups"].items():
        _require(_KEY.fullmatch(key) and isinstance(name, str), f"invalid group {key}")
        _label(name, key)
    _rows(catalog["regions"], dict(key=str, name=str), "regions", ("key", "name"))
    reserved_groups = {"Boss Rewards", *_FLAG_GROUPS.values()}
    for region in catalog["regions"]:
        _require(region["name"] not in reserved_groups, "region name collides with location group")
    _rows(catalog["items"], _ITEM_FIELDS, "items", ("id", "key", "name", "article"))
    _rows(catalog["locations"], _LOCATION_FIELDS, "locations", ("id", "key", "name", "game_key"))
    for table in _ID_RANGES:
        _registered(table, catalog[table], ledger[table])
    _items(catalog)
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
            {key: row[key] for key in ("id", "key", "name", "kind", "group", "count", "unique")}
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


def _header(catalog):
    items = "\n".join(
        f"""    Item{{{row["id"]},
         "{row["article"]}",
         {row["count"]}, {str(row["unique"]).lower()}}},"""
        for row in catalog["items"]
    )
    locations = "\n".join(
        f"""    Location{{{row["id"]}, "{row["game_key"]}",
             LocationKind::k{row["kind"].title()},
             {row["vanilla_item"]}, {row["vanilla_count"]}}},"""
        for row in catalog["locations"]
    )
    return f"""// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Generated by tools/shared_data.py.
#ifndef SHARED_DATA_H_
#define SHARED_DATA_H_

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace cvap::shared_data {{

inline constexpr std::int32_t kSchemaVersion = {catalog["schema_version"]};
inline constexpr std::int32_t kDataVersion = {catalog["data_version"]};

struct Item {{
  std::int32_t id;
  std::string_view article;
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

}}  // namespace cvap::shared_data

#endif  // SHARED_DATA_H_
"""


def _generate(source, output):
    catalog, ledger = (
        json.loads((source / filename).read_text(encoding="utf-8"), object_pairs_hook=_object)
        for filename in ("catalog.json", "ids.json")
    )
    _validate(catalog, ledger)
    for table in _ID_RANGES:
        catalog[table].sort(key=lambda row: row["id"])
    catalog["regions"].sort(key=lambda row: row["key"])
    for row in catalog["locations"]:
        row["flags"].sort()

    world = {**catalog, "location_groups": _location_groups(catalog)}
    artifacts = {
        "shared_data.h": _header(catalog),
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
    parser.add_argument("--output", type=Path, default=_ROOT / "build" / "shared-data")
    args = parser.parse_args()
    try:
        _generate(args.data, args.output)
    except (ValueError, OSError) as error:
        print(f"Shared data: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
