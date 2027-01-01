"""Test the installable archive and run its Lua with the PopTracker callback surface."""

import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile

PACK = Path(__file__).resolve().parents[1]
ROOT = PACK.parent
LUA = os.environ.get("LUA", "lua")


def package(scratch, name, projection=None, maps=None, options=()):
    """Build a ZIP and extract it.

    From the shared projection or a synthetic one, with a map bundle if given, and the
    packager's other options.
    """
    archive = scratch / f"{name}.zip"
    command = [sys.executable, str(PACK / "package.py"), "--output", str(archive), *options]
    if projection is not None:
        path = scratch / f"{name}.json"
        path.write_text(json.dumps(projection), encoding="utf-8")
        command += ["--projection", str(path)]
    if maps is not None:
        command += ["--maps", str(maps)]
    subprocess.run(command, check=True, stdout=subprocess.DEVNULL)
    directory = scratch / name
    with zipfile.ZipFile(archive) as packed:
        assert packed.testzip() is None
        packed.extractall(directory)
    return directory


def read(directory, path):
    return json.loads((directory / path).read_text(encoding="utf-8"))


def write_bindings(directory, *, checks_only=False):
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
    on_map = {}
    if not checks_only:
        on_map = {row["short_name"]: row for row in read(directory, "data/map_locations.json")}
    for location in read(directory, "data/locations.json"):
        (section,) = location["sections"]
        (visibility,) = location["visibility_rules"]
        (access,) = section["access_rules"]
        target = ""
        if not checks_only:
            # The map variant's location: the same check and rules, in a plain section.
            marker = on_map[location["short_name"]]
            (plain,) = marker["sections"]
            assert marker["visibility_rules"] == [visibility] and plain["access_rules"] == [access]
            assert "hosted_item" not in plain and plain.get("item_count", 1) == 1
            target = f"{marker['name']}/{plain['name']}"
        lines.append(
            f"{location['short_name']}\t{section['hosted_item']}\t{visibility}\t{access}"
            f"\t{target}\n"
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


def png(width, height):
    """A PNG's signature and header: all the packager reads of an image."""
    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + struct.pack(">I", 13) + b"IHDR" + header + b"\0\0\0\0"


def map_bundle(path, keys, change=None):
    """A made-up map bundle as tools/radar_map.py writes it.

    A 40x50 image and a marker per check; change(manifest, files) may break it.
    """
    files = {"images/underground.png": png(40, 50)}
    manifest = {
        "format": 1,
        "version": "underground-9",
        "provenance": "Made up for the tests.",
        "maps": {
            "underground": {
                "img": "images/underground.png",
                "width": 40,
                "height": 50,
                "location_size": 7,
                "markers": {key: [index, 2 * index] for index, key in enumerate(keys)},
                "source": {"build": "Test"},
            }
        },
    }
    if change:
        change(manifest, files)
    manifest.setdefault(
        "files", {name: hashlib.sha256(data).hexdigest() for name, data in files.items()}
    )
    with zipfile.ZipFile(path, "w") as archive:
        archive.writestr("bundle.json", json.dumps(manifest))
        for name, data in files.items():
            archive.writestr(name, data)
    return path


class PackTest(unittest.TestCase):
    """Both variants from fresh extractions of the five-check preview fixture, all calibrated."""

    def setUp(self):
        self.assertIsNotNone(shutil.which(LUA), "Install Lua or set LUA to its executable")
        self.scratch = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.scratch)
        self.shipped = package(self.scratch, "shipped", options=["--preview"])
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
        self.assertEqual({row["id"] for row in self.tracker["items"]}, set(range(610000, 610005)))
        self.assertEqual(
            {row["id"] for row in self.tracker["locations"]}, set(range(611000, 611005))
        )
        self.assertTrue(all("vanilla_item" not in row for row in self.tracker["locations"]))

    def test_no_reward_counters(self):
        """The pack ships check rows, the status line, the settings and only the Seal's counter."""
        items = {row["codes"] for row in read(self.shipped, "data/items.json")}
        self.assertEqual(
            items, {"tracking_status", "extra_pickups", "oliver_seal", "seal_oliver_collins"}
        )
        keys = [row["key"] for row in self.tracker["locations"]]
        rows = {f"check_{key}" for key in keys}
        checks = read(self.shipped, "checks/layout.json")
        self.assertEqual(set(layout_codes(checks)), rows | items)
        # The map variant is the map alone; the options are in the pack settings popup and each
        # check is in its marker's popup.
        layouts = read(self.shipped, "map/layout.json")
        self.assertEqual(set(layouts), {"tracker_default", "settings_popup"})
        self.assertEqual(layouts["tracker_default"]["type"], "map")
        self.assertEqual(set(layout_codes(layouts["tracker_default"])), set())
        self.assertEqual(
            set(layout_codes(layouts["settings_popup"])),
            {"extra_pickups", "oliver_seal", "room_error", "seal_oliver_collins"},
        )
        # Each marker names its check once, in plain words: no section name without a rule, and
        # Oliver's names the Seal and its setting.
        for location in read(self.shipped, "data/map_locations.json"):
            name = (
                "Requires 1 × Seal: Oliver Collins when Oliver Seal is on"
                if location["short_name"] == "oliver"
                else ""
            )
            self.assertEqual([section["name"] for section in location["sections"]], [name])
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
        self.assertEqual(
            items,
            {"tracking_status", "extra_pickups", "oliver_seal", "awake_mj018", "antique_coin"},
        )
        self.run_lua(directory, "gated")

    def test_unknown_rule_callbacks(self):
        self.run_lua(self.synthetic("unknown", {"999999": 1}), "unknown")


class PublicPackTest(unittest.TestCase):
    """The release's pack: Checks Only alone, with no map art, the same bytes from each build."""

    def setUp(self):
        self.assertIsNotNone(shutil.which(LUA), "Install Lua or set LUA to its executable")
        self.scratch = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.scratch)
        self.options = ["--public", "--version", "1.2.3-preview.1", "--mtime", "1767225600"]
        self.public = package(self.scratch, "public", options=self.options)
        self.full = package(self.scratch, "full")

    def test_checks_only_without_map_files(self):
        manifest = read(self.public, "manifest.json")
        self.assertEqual(set(manifest["variants"]), {"checks"})
        self.assertEqual(manifest["package_version"], "1.2.3-preview.1")
        files = {path.relative_to(self.public).as_posix() for path in self.public.rglob("*")}
        for name in ("route.json", "images/underground.png", "map/layout.json", "maps.json"):
            self.assertNotIn(name, files)
        self.assertNotIn("data/map_locations.json", files)
        for name in (
            "tracker.json",
            "data/items.json",
            "data/locations.json",
            "checks/layout.json",
        ):
            self.assertEqual(read(self.public, name), read(self.full, name))

    def test_uncalibrated_checks_leave_checks_only(self):
        # #124: 29 of the 34 checks have no calibrated marker, so even a development pack has
        # Checks Only alone, and no position is guessed for them.
        for directory in (self.public, self.full):
            with self.subTest(directory=directory.name):
                self.assertEqual(set(read(directory, "manifest.json")["variants"]), {"checks"})
                rows = read(directory, "data/locations.json")
                self.assertEqual(len(rows), 34)
                self.assertEqual(len({row["name"] for row in rows}), 34)
                self.assertEqual(rows[26]["name"], "City Center passage")
                landmarks = read(PACK, "landmarks.json")
                for row in rows:
                    self.assertEqual(bool(row["map_locations"]), row["short_name"] in landmarks)
                self.assertEqual(sum(bool(row["map_locations"]) for row in rows), 5)
        bundle = map_bundle(self.scratch / "maps.zip", read(PACK, "landmarks.json"))
        result = subprocess.run(
            [
                sys.executable,
                str(PACK / "package.py"),
                "--output",
                str(self.scratch / "mapped.zip"),
                "--maps",
                str(bundle),
            ],
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(result.returncode, 1)
        self.assertIn("no calibrated marker for awake_add1", result.stderr)
        self.assertFalse((self.scratch / "mapped.zip").exists())

    def test_same_bytes_each_build(self):
        again = self.scratch / "again.zip"
        command = [sys.executable, str(PACK / "package.py"), "--output", str(again)]
        subprocess.run([*command, *self.options], check=True, stdout=subprocess.DEVNULL)
        self.assertEqual(again.read_bytes(), (self.scratch / "public.zip").read_bytes())
        with zipfile.ZipFile(again) as archive:
            names = archive.namelist()
            self.assertEqual(names, sorted(names))
            self.assertEqual(
                {info.date_time for info in archive.infolist()}, {(2026, 1, 1, 0, 0, 0)}
            )

    def test_refuses_a_map(self):
        bundle = map_bundle(self.scratch / "maps.zip", [])
        command = [
            sys.executable,
            str(PACK / "package.py"),
            "--output",
            str(self.scratch / "x.zip"),
        ]
        result = subprocess.run(
            [*command, "--public", "--maps", str(bundle)], capture_output=True, check=False
        )
        self.assertEqual(result.returncode, 1)
        self.assertFalse((self.scratch / "x.zip").exists())

    def test_checks_callbacks(self):
        write_bindings(self.public, checks_only=True)
        subprocess.run(
            [LUA, str(PACK / "tests/callbacks.lua"), str(self.public), "checks", "underground"],
            check=True,
        )


class MapBundleTest(unittest.TestCase):
    """The map comes from a checked bundle, or packaging fails; without one the pack's own art."""

    def setUp(self):
        self.scratch = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.scratch)
        self.keys = ["first_chest", "locker_coin", "awake_add4", "awake_uc4", "oliver"]

    def test_packages_the_bundle_map_and_markers(self):
        directory = package(
            self.scratch,
            "mapped",
            maps=map_bundle(self.scratch / "maps.zip", self.keys),
            options=["--preview"],
        )
        (route,) = read(directory, "route.json")
        self.assertEqual((route["img"], route["location_size"]), ("images/underground.png", 7))
        self.assertEqual((directory / "images/underground.png").read_bytes(), png(40, 50))
        for location in read(directory, "data/map_locations.json"):
            (place,) = location["map_locations"]
            index = self.keys.index(location["short_name"])
            self.assertEqual(
                (place["map"], place["x"], place["y"]), ("underground", index, 2 * index)
            )
        provenance = read(directory, "maps.json")
        self.assertEqual(provenance["version"], "underground-9")
        self.assertEqual(provenance["provenance"], "Made up for the tests.")
        bundle = (self.scratch / "maps.zip").read_bytes()
        self.assertEqual(provenance["sha256"], hashlib.sha256(bundle).hexdigest())

    def test_without_a_bundle_keeps_the_pack_art(self):
        directory = package(self.scratch, "plain", options=["--preview"])
        self.assertEqual(read(directory, "route.json"), read(PACK, "pack/route.json"))
        self.assertFalse((directory / "maps.json").exists())

    def test_rejects_a_bad_bundle(self):
        def drop_marker(manifest, files):
            del manifest["maps"]["underground"]["markers"]["oliver"]

        def wrong_size(manifest, files):
            files["images/underground.png"] = png(41, 50)

        def wrong_digest(manifest, files):
            manifest["files"] = {"images/underground.png": "0" * 64}

        def extra_file(manifest, files):
            files["images/other.png"] = png(1, 1)
            manifest["files"] = {"images/underground.png": hashlib.sha256(png(40, 50)).hexdigest()}

        def other_format(manifest, files):
            manifest["format"] = 2

        cases = {
            "missing": None,
            "no marker": drop_marker,
            "image size": wrong_size,
            "checksum": wrong_digest,
            "unlisted file": extra_file,
            "format": other_format,
        }
        for name, change in cases.items():
            with self.subTest(name):
                bundle = self.scratch / f"{name}.zip"
                if change is not None:
                    map_bundle(bundle, self.keys, change)
                archive = self.scratch / f"{name}-pack.zip"
                result = subprocess.run(
                    [
                        sys.executable,
                        str(PACK / "package.py"),
                        "--output",
                        str(archive),
                        "--preview",
                        "--maps",
                        str(bundle),
                    ],
                    capture_output=True,
                    text=True,
                )
                self.assertEqual(result.returncode, 1, result.stderr)
                self.assertIn("package.py:", result.stderr)
                self.assertFalse(archive.exists())


if __name__ == "__main__":
    unittest.main()
