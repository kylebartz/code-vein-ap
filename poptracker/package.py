"""Build the installable Underground ZIP from the shared tracker projection."""

import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time
import zipfile

PACK = Path(__file__).resolve().parent
ROOT = PACK.parent

# The map bundle's layout that this packager reads (tools/radar_map.py, BUNDLE_FORMAT).
MAPS_FORMAT = 1
# Each packaged feature's toggle: its name and images (images/<prefix>_on.png and _off.png).
FEATURES = {"extra_pickups": ("Extra pickups", "extra"), "oliver_seal": ("Oliver Seal", "seal")}
# The map variant's files, which the public pack leaves out: it ships no map art, neither the
# placeholder nor one drawn from the game (docs/scope.md, "PopTracker pack").
MAP_FILES = ("route.json", "images/underground.png", "map/layout.json", "data/map_locations.json")
# The earliest date a ZIP member can carry (1980-01-01), the members' date by default.
ZIP_EPOCH = 315532800


def lua(value):
    """Serialize the generated JSON subset used by the tracker."""
    if value is None:
        return "nil"
    if isinstance(value, dict):
        return "{" + ",".join(f"[{lua(key)}]={lua(entry)}" for key, entry in value.items()) + "}"
    if isinstance(value, list):
        return "{" + ",".join(map(lua, value)) + "}"
    return json.dumps(value, ensure_ascii=False)


def item(code, name, image, kind="static", **fields):
    return {"codes": code, "name": name, "img": f"images/{image}.png", "type": kind, **fields}


def item_widget(code, size):
    return {"type": "item", "item": code, "item_size": size, "item_h_alignment": "center"}


def access_items(data):
    """The items some location's rule counts: the only receipts the tracker shows."""
    required = {int(code) for row in data["locations"] for code in row["requires"]}
    return [row for row in data["items"] if row["id"] in required]


def requirement_widgets(data):
    """Any items a rule requires, as a grid of icons (Oliver's Seal in the preview)."""
    required = access_items(data)
    if not required:
        return []
    return [
        {"type": "text", "text": "Access requirements"},
        {
            "type": "itemgrid",
            "rows": [[row["key"] for row in required]],
            "item_size": "54,54",
            "item_margin": "3,3",
        },
    ]


def layout(data, with_map):
    """The variant's layout.

    Checks Only: the checks list over the options. The map variant: the map alone, each check in
    its marker's popup, and in PopTracker's pack settings (settings_popup) the feature settings,
    the room error when there is one, and any required items.
    """
    if with_map:
        return {
            "tracker_default": {"type": "map", "maps": ["underground"], "background": "#101417"},
            "settings_popup": {
                "type": "array",
                "orientation": "vertical",
                "margin": "8,8",
                "background": "#151c20",
                # Left-aligned: the popup is as wide as what it shows, the error only when set.
                "content": [
                    *(
                        {**item_widget(code, "182,29"), "item_h_alignment": "left"}
                        for code in FEATURES
                    ),
                    {**item_widget("room_error", "372,22"), "item_h_alignment": "left"},
                    *requirement_widgets(data),
                ],
            },
        }
    checks = {
        "type": "array",
        "orientation": "vertical",
        "content": [
            {"type": "text", "text": "Checks"},
            {
                "type": "itemgrid",
                "rows": [[f"check_{row['key']}"] for row in data["locations"]],
                "item_size": "320,26",
                "item_margin": "1,1",
            },
        ],
    }
    requirements = requirement_widgets(data) or [
        {"type": "text", "text": "Packaged rules: no item requirements"}
    ]
    options = {
        "type": "array",
        "orientation": "vertical",
        "margin": "12,0",
        "content": [
            item_widget("tracking_status", "386,30"),
            *(item_widget(code, "182,29") for code in FEATURES),
            *requirements,
        ],
    }
    return {
        "tracker_default": {
            "type": "array",
            "orientation": "horizontal",
            "margin": "7,4",
            "background": "#151c20",
            "content": [checks, options],
            "dock": "bottom",
        }
    }


def read_maps(path, data):
    """The map bundle's manifest and files, checked.

    Checks its format, each file's SHA-256 and PNG size, and a marker for every check. Raises
    ValueError on any mismatch.
    """
    try:
        with zipfile.ZipFile(path) as archive:
            files = {name: archive.read(name) for name in archive.namelist()}
    except (OSError, zipfile.BadZipFile) as error:
        raise ValueError(f"no map bundle at {path}: {error}") from error
    manifest = json.loads(files.pop("bundle.json", b"null"))
    if not isinstance(manifest, dict) or manifest.get("format") != MAPS_FORMAT:
        raise ValueError(f"{path} is not a map bundle of format {MAPS_FORMAT}")
    if set(manifest["files"]) != set(files):
        raise ValueError(f"{path} lists {sorted(manifest['files'])} but holds {sorted(files)}")
    for name, digest in manifest["files"].items():
        if hashlib.sha256(files[name]).hexdigest() != digest:
            raise ValueError(f"{path}: {name} doesn't match its SHA-256")
    for name, entry in manifest["maps"].items():
        image = files.get(entry["img"], b"")
        if image[:8] != b"\x89PNG\r\n\x1a\n" or image[16:24] != struct.pack(
            ">II", entry["width"], entry["height"]
        ):
            raise ValueError(
                f"{path}: {entry['img']} isn't a {entry['width']}x{entry['height']} PNG"
            )
        missing = {row["key"] for row in data["locations"]} - set(entry["markers"])
        if name == "underground" and missing:
            raise ValueError(f"{path}: no marker for {', '.join(sorted(missing))}")
    if "underground" not in manifest["maps"]:
        raise ValueError(f"{path} has no underground map")
    return manifest, files


def uncalibrated(data, landmarks):
    """The checks with no calibrated map marker (landmarks.json), in catalog order."""
    return [row["key"] for row in data["locations"] if row["key"] not in landmarks]


def location_rows(data, landmarks):
    """Checks Only's locations: each check's row (check_<key>) hosted in its one section."""
    # An item with a feature is in the seed only while it is on: the label says so.
    items = {}
    for row in data["items"]:
        setting = FEATURES[row["feature"]][0] if row["feature"] else None
        items[str(row["id"])] = row["name"] + (f" when {setting} is on" if setting else "")
    for row in data["locations"]:
        key = row["key"]
        if key in landmarks:
            title, x, y = landmarks[key]
            markers = [{"map": "underground", "x": x, "y": y}]
        else:
            # Not calibrated (#124): a row in Checks Only, never a guessed map position.
            _, _, where = row["name"].partition(" - ")
            if not where:
                raise ValueError(f"no landmark in location name for {key}")
            title = where[0].upper() + where[1:]
            markers = []
        if "missable" in row["flags"]:
            title += " (missable)"
        row["title"] = title
        requirements = ", ".join(
            f"{count} × {items.get(code, '?')}" for code, count in row["requires"].items()
        )
        # The map variant's section: a plain one, named only to show a rule (#129).
        row["map_section"] = f"Requires {requirements}" if requirements else ""
        yield {
            "name": title,
            "short_name": key,
            "map_locations": markers,
            "visibility_rules": [f"$IsVisible|{key}"],
            "sections": [
                {
                    "name": f"Requires {requirements}" if requirements else "No item requirements",
                    "hosted_item": f"check_{key}",
                    "item_count": 0,
                    "item_size": "320,26",
                    "clear_as_group": False,
                    "access_rules": [f"^$Access|{key}"],
                }
            ],
        }


def map_location_rows(locations, data):
    """The map variant's locations.

    Each check's marker has one plain section that PopTracker marks itself; init.lua keeps it in
    step with the check's row.
    """
    for location, row in zip(locations, data["locations"]):
        (section,) = location["sections"]
        yield {
            "name": location["name"],
            "short_name": location["short_name"],
            "map_locations": location["map_locations"],
            "visibility_rules": location["visibility_rules"],
            "sections": [{"name": row["map_section"], "access_rules": section["access_rules"]}],
        }


def build(
    output, projection=None, maps=None, public=False, version=None, mtime=ZIP_EPOCH, preview=False
):
    """Generate pack resources and write a root-level PopTracker manifest.

    maps: a map bundle (tools/radar_map.py) whose map and markers replace the pack's own artwork;
    an invalid or missing one raises ValueError. public: Checks Only alone, without the map
    variant's files (the release's pack). Checks Only is also alone while a check has no
    calibrated marker, and a bundle is then refused. version: the manifest's package_version.
    preview: the five-check fixture's projection, for tests. Every member is dated mtime (seconds
    since 1970) and the members are sorted, so the same sources give the same bytes.
    """
    if public and maps is not None:
        raise ValueError("the public pack has no map: --public and --maps exclude each other")
    if projection is None:
        with tempfile.TemporaryDirectory() as directory:
            command = [sys.executable, str(ROOT / "tools/shared_data.py"), "--output", directory]
            subprocess.run([*command, *(["--preview"] if preview else [])], check=True)
            projection = (Path(directory) / "tracker.json").read_bytes()

    data = json.loads(projection)
    if data["schema_version"] != 2 or set(data["features"]) != set(FEATURES):
        raise ValueError("Unsupported tracker schema")
    landmarks = json.loads((PACK / "landmarks.json").read_text(encoding="utf-8"))
    missing = uncalibrated(data, landmarks)
    if maps is not None and missing:
        raise ValueError(f"no calibrated marker for {', '.join(missing)}: the map is refused")
    checks_only = public or bool(missing)
    replaced = {}
    if maps is not None:
        bundle, bundle_files = read_maps(maps, data)
        entry = bundle["maps"]["underground"]
        landmarks = {
            key: [title, *entry["markers"][key]] for key, (title, _, _) in landmarks.items()
        }
        route = json.loads((PACK / "pack/route.json").read_text(encoding="utf-8"))
        route[0].update(img=entry["img"], location_size=entry["location_size"])
        replaced = {
            "route.json": json.dumps(route, indent=2).encode(),
            entry["img"]: bundle_files[entry["img"]],
            "maps.json": json.dumps(
                {
                    "version": bundle["version"],
                    "sha256": hashlib.sha256(Path(maps).read_bytes()).hexdigest(),
                    "provenance": bundle["provenance"],
                    "source": entry["source"],
                },
                indent=1,
            ).encode(),
        }
    locations = list(location_rows(data, landmarks))
    items = [
        item(row["key"], row["name"], "requirement", "consumable", max_quantity=-1)
        for row in access_items(data)
    ]
    items += [
        item(
            "tracking_status",
            "Tracking status",
            "status",
            overlay_font_size=14,
            overlay_align="center",
        ),
    ]
    items += [
        item(
            code,
            name,
            f"{prefix}_on",
            "toggle",
            disabled_img=f"images/{prefix}_off.png",
            initial_active_state=data["features"][code],
        )
        for code, (name, prefix) in FEATURES.items()
    ]
    generated = {
        "data/items.json": items,
        "data/locations.json": locations,
        "data/map_locations.json": list(map_location_rows(locations, data)),
        "map/layout.json": layout(data, with_map=True),
        "checks/layout.json": layout(data, with_map=False),
    }

    manifest = json.loads((PACK / "pack/manifest.json").read_text(encoding="utf-8"))
    if version is not None:
        manifest["package_version"] = version
    if checks_only:
        manifest["variants"] = {"checks": manifest["variants"]["checks"]}

    contents = {
        path.relative_to(PACK / "pack").as_posix(): path.read_bytes()
        for path in (PACK / "pack").rglob("*")
        if path.is_file()
    }
    contents.update(replaced)
    contents.update(
        {path: json.dumps(value, ensure_ascii=False).encode() for path, value in generated.items()}
    )
    contents["manifest.json"] = (json.dumps(manifest, indent=2, ensure_ascii=False) + "\n").encode()
    contents["tracker.json"] = projection
    contents["scripts/catalog.lua"] = ("return " + lua(data) + "\n").encode()
    if checks_only:
        for name in MAP_FILES:
            contents.pop(name, None)

    date = time.gmtime(max(mtime, ZIP_EPOCH))[:6]
    output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(output, "w") as archive:
        for name in sorted(contents):
            info = zipfile.ZipInfo(name, date)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            archive.writestr(info, contents[name])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--output", type=Path, default=ROOT / "build/poptracker/code-vein-poptracker-0.1.0.zip"
    )
    parser.add_argument(
        "--projection",
        type=Path,
        help="package this tracker.json instead of generating it (the pack tests' synthetic rules)",
    )
    parser.add_argument(
        "--maps",
        type=Path,
        help="package the maps of this bundle (tools/radar_map.py); fails if it is missing or "
        "invalid. Without it the pack keeps its own placeholder artwork: never distribute that",
    )
    parser.add_argument(
        "--public",
        action="store_true",
        help="Checks Only alone, with no map art: the pack a release ships",
    )
    parser.add_argument("--version", help="the manifest's package_version (the release's version)")
    parser.add_argument(
        "--preview",
        action="store_true",
        help="package the five-check preview fixture (tests only; the current mod refuses its rooms)",
    )
    parser.add_argument(
        "--mtime",
        type=int,
        default=ZIP_EPOCH,
        help="the members' date in seconds since 1970 (the commit's time for a release)",
    )
    args = parser.parse_args()
    try:
        build(
            args.output,
            args.projection.read_bytes() if args.projection else None,
            args.maps,
            public=args.public,
            version=args.version,
            mtime=args.mtime,
            preview=args.preview,
        )
    except ValueError as error:
        sys.exit(f"package.py: {error}")
    print(args.output)
