"""Build the installable Underground ZIP from the shared tracker projection."""

import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

PACK = Path(__file__).resolve().parent
ROOT = PACK.parent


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


def layout(data, with_map):
    receipts = {
        "type": "array",
        "orientation": "vertical",
        "content": [
            {"type": "text", "text": "Server receipts / Manual tally"},
            {
                "type": "itemgrid",
                "rows": [[row["key"] for row in data["items"]]],
                "item_size": "54,54",
                "item_margin": "3,3",
            },
        ],
    }
    options = {
        "type": "array",
        "orientation": "vertical",
        "content": [
            item_widget("tracking_status", "386,30"),
            item_widget("extra_pickups", "182,29"),
        ],
    }
    controls = {
        "type": "array",
        "orientation": "horizontal",
        "margin": "7,4",
        "background": "#151c20",
        "content": [receipts, options],
        "dock": "bottom",
    }
    if not with_map:
        return {"tracker_default": controls}
    return {
        "tracker_default": {
            "type": "dock",
            "background": "#12181c",
            "content": [controls, {"type": "map", "maps": ["underground"]}],
        }
    }


def location_rows(data, landmarks):
    items = {str(row["id"]): row["name"] for row in data["items"]}
    for row in data["locations"]:
        key = row["key"]
        title, x, y = landmarks[key]
        if "missable" in row["flags"]:
            title += " (missable)"
        requirements = ", ".join(
            f"{count} × {items.get(code, '?')}" for code, count in row["requires"].items()
        )
        section = f"Requires {requirements}" if requirements else "No item requirements"
        row["section"] = f"@{title}/{section}"
        yield {
            "name": title,
            "short_name": key,
            "map_locations": [{"map": "underground", "x": x, "y": y}],
            "visibility_rules": [f"$IsVisible|{key}"],
            "sections": [
                {
                    "name": section,
                    "item_count": 1,
                    "hosted_item": f"access_{key}",
                    "access_rules": [f"^$Access|{key}"],
                    "chest_opened_img": "images/cleared.png",
                    "chest_unopened_img": "images/remaining.png",
                }
            ],
        }


def build(output):
    """Generate pack resources and write a root-level PopTracker manifest."""
    with tempfile.TemporaryDirectory() as directory:
        subprocess.run(
            [sys.executable, str(ROOT / "tools/shared_data.py"), "--output", directory],
            check=True,
        )
        projection = (Path(directory) / "tracker.json").read_bytes()

    data = json.loads(projection)
    if data["schema_version"] != 1:
        raise ValueError("Unsupported tracker schema")
    landmarks = json.loads((PACK / "landmarks.json").read_text(encoding="utf-8"))
    locations = list(location_rows(data, landmarks))
    items = [
        item(row["key"], row["name"], row["key"], "consumable", max_quantity=-1)
        for row in data["items"]
    ]
    items += [
        item(
            f"access_{row['key']}",
            "Check status",
            "access",
            overlay_font_size=10,
            overlay_align="center",
        )
        for row in data["locations"]
    ]
    items += [
        item(
            "tracking_status",
            "Tracking status",
            "status",
            overlay_font_size=14,
            overlay_align="center",
        ),
        item(
            "extra_pickups",
            "Extra pickups",
            "extra_on",
            "toggle",
            disabled_img="images/extra_off.png",
            initial_active_state=data["features"]["extra_pickups"],
        ),
    ]
    generated = {
        "data/items.json": items,
        "data/locations.json": locations,
        "map/layout.json": layout(data, with_map=True),
        "items/layout.json": layout(data, with_map=False),
    }

    output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(output, "w", zipfile.ZIP_DEFLATED) as archive:
        for path in sorted((PACK / "pack").rglob("*")):
            if path.is_file():
                archive.write(path, path.relative_to(PACK / "pack"))
        for path, value in generated.items():
            archive.writestr(path, json.dumps(value, ensure_ascii=False))
        archive.writestr("tracker.json", projection)
        archive.writestr("scripts/catalog.lua", "return " + lua(data) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--output", type=Path, default=ROOT / "build/poptracker/code-vein-poptracker-0.1.0.zip"
    )
    args = parser.parse_args()
    build(args.output)
    print(args.output)
