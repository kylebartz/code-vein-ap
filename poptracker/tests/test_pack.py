"""Test the installable archive and run its Lua with the PopTracker callback surface."""

import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile

PACK = Path(__file__).resolve().parents[1]
ROOT = PACK.parent
LUA = os.environ.get("LUA", "lua")


def package(scratch, name, projection=None):
    """Build a ZIP (from the shared projection, or a synthetic one) and extract it."""
    archive = scratch / f"{name}.zip"
    command = [sys.executable, str(PACK / "package.py"), "--output", str(archive)]
    if projection is not None:
        path = scratch / f"{name}.json"
        path.write_text(json.dumps(projection), encoding="utf-8")
        command += ["--projection", str(path)]
    subprocess.run(command, check=True, stdout=subprocess.DEVNULL)
    directory = scratch / name
    with zipfile.ZipFile(archive) as packed:
        assert packed.testzip() is None
        packed.extractall(directory)
    return directory


def read(directory, path):
    return json.loads((directory / path).read_text(encoding="utf-8"))


def write_bindings(directory):
    """Give the Lua harness the packaged items and each location's bindings, as TSV."""
    items = read(directory, "data/items.json")
    lines = []
    for row in items:
        active = str(row.get("initial_active_state", False)).lower()
        lines.append(f"{row['codes']}\t{row['type']}\t{active}\n")
    (directory / "test-items.tsv").write_text(
        "".join(lines),
        encoding="utf-8",
    )
    lines = []
    for location in read(directory, "data/locations.json"):
        (section,) = location["sections"]
        (visibility,) = location["visibility_rules"]
        (access,) = section["access_rules"]
        lines.append(
            f"{location['short_name']}\t{section['hosted_item']}\t{visibility}\t{access}\n"
        )
    (directory / "test-bindings.tsv").write_text("".join(lines), encoding="utf-8")


def layout_codes(node):
    """Every item code a layout shows."""
    if isinstance(node, dict):
        if node.get("type") == "item":
            yield node["item"]
        for row in node.get("rows", []):
            yield from row
        for child in node.values():
            yield from layout_codes(child)
    elif isinstance(node, list):
        for child in node:
            yield from layout_codes(child)


class PackTest(unittest.TestCase):
    """Load the published pack entry points from fresh extractions."""

    def setUp(self):
        self.assertIsNotNone(shutil.which(LUA), "Install Lua or set LUA to its executable")
        self.scratch = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.scratch)
        self.shipped = package(self.scratch, "shipped")
        self.tracker = read(self.shipped, "tracker.json")

    def run_lua(self, directory, scenario):
        write_bindings(directory)
        for variant in ("map", "checks"):
            with self.subTest(variant=variant, scenario=scenario):
                subprocess.run(
                    [LUA, str(PACK / "tests/callbacks.lua"), str(directory), variant, scenario],
                    check=True,
                )

    def test_archive(self):
        manifest = read(self.shipped, "manifest.json")
        self.assertEqual(manifest["game_name"], "Code Vein")
        self.assertEqual(set(manifest["variants"]), {"map", "checks"})
        self.assertEqual({row["id"] for row in self.tracker["items"]}, set(range(610000, 610004)))
        self.assertEqual(
            {row["id"] for row in self.tracker["locations"]}, set(range(611000, 611005))
        )
        self.assertTrue(all("vanilla_item" not in row for row in self.tracker["locations"]))

    def test_no_reward_counters(self):
        """The ungated seed ships only check rows, the status line and the setting."""
        items = {row["codes"] for row in read(self.shipped, "data/items.json")}
        self.assertEqual(items, {"tracking_status", "extra_pickups"})
        keys = [row["key"] for row in self.tracker["locations"]]
        rows = {f"check_{key}" for key in keys}
        for variant in ("map", "checks"):
            codes = set(layout_codes(read(self.shipped, f"{variant}/layout.json")))
            self.assertEqual(codes, rows | items, variant)
        names = {path.name for path in (self.shipped / "images").iterdir()}
        for row in self.tracker["items"]:
            self.assertNotIn(f"{row['key']}.png", names)
        hosted = [
            location["sections"][0]["hosted_item"]
            for location in read(self.shipped, "data/locations.json")
        ]
        self.assertEqual(hosted, [f"check_{key}" for key in keys])

    def test_shipped_callbacks(self):
        self.run_lua(self.shipped, "shipped")

    def synthetic(self, name, requires):
        """The same projection with a rule on Oliver: the preview itself has no item gates."""
        projection = json.loads(json.dumps(self.tracker))
        (oliver,) = [row for row in projection["locations"] if row["key"] == "oliver"]
        oliver["requires"] = requires
        return package(self.scratch, name, projection)

    def test_gated_callbacks(self):
        directory = self.synthetic("gated", {"610000": 2, "610003": 1})
        items = {row["codes"] for row in read(directory, "data/items.json")}
        self.assertEqual(items, {"tracking_status", "extra_pickups", "awake_mj018", "antique_coin"})
        self.run_lua(directory, "gated")

    def test_unknown_rule_callbacks(self):
        self.run_lua(self.synthetic("unknown", {"999999": 1}), "unknown")


if __name__ == "__main__":
    unittest.main()
