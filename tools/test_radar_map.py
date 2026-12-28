"""Tests for radar_map.py on made-up meshes, actors and areas: `task test`.

Every expectation is worked out by hand from the shapes below: a square floor, a bridge over it,
a corridor with a door's hinge at one side of its gap.
"""

import hashlib
import io
import json
import math
from pathlib import Path
import shutil
import struct
import tempfile
import unittest
from unittest import mock
import zipfile

import radar_map

MAP = "CodeVein/Content/Environment/St02_Underpass/Maps/St02_Underpass_GameBP.umap"


def square(left, bottom, size, height):
    """A flat square floor as two triangles that share the diagonal."""
    a, b = (left, bottom, height), (left + size, bottom, height)
    c, d = (left + size, bottom + size, height), (left, bottom + size, height)
    return [("mesh", [a, b, c]), ("mesh", [a, c, d])]


def strip(x0, x1, y0, y1, height):
    a, b, c, d = (x0, y0, height), (x1, y0, height), (x1, y1, height), (x0, y1, height)
    return [("mesh", [a, b, c]), ("mesh", [a, c, d])]


def wall_length(pieces, **match):
    return sum(
        math.dist(start, end)
        for start, end, _, over_lower in pieces
        if "over_lower" not in match or over_lower == match["over_lower"]
    )


class ProjectionTest(unittest.TestCase):
    """World X and Y to pixels, seen from above."""

    def test_rotation_zero_puts_x_up_and_y_right(self):
        projection = radar_map.Projection([(0, 0), (100, 50)], 0, 120, 10)
        self.assertEqual(projection.scale, 1.0)
        self.assertEqual(projection.width, 70)
        self.assertEqual(projection(100, 0), (10.0, 10.0))  # +X is the top
        self.assertEqual(projection(0, 50), (60.0, 110.0))  # +Y is the right

    def test_half_turn_puts_x_down_and_y_left(self):
        projection = radar_map.Projection([(0, 0), (100, 50)], 180, 120, 10)
        self.assertEqual(projection(0, 50), (10.0, 10.0))
        self.assertEqual(projection(100, 0), (60.0, 110.0))

    def test_door_yaw_turns_with_the_map(self):
        projection = radar_map.Projection([(0, 0), (100, 100)], 0, 120, 10)
        self.assertAlmostEqual(projection.angle(0), -math.pi / 2)  # +X: up the image
        self.assertAlmostEqual(projection.angle(90), 0.0)  # +Y: to the right

    def test_rejects_a_rotation_off_the_quarter_turns(self):
        with self.assertRaises(ValueError):
            radar_map.Projection([(0, 0), (1, 1)], 45, 100, 0)


class CanvasTest(unittest.TestCase):
    """Opaque shapes drawn large and averaged down: one anti-aliased edge, no seams."""

    def pixel(self, canvas, x, y):
        row = canvas.pixels()[y]
        return tuple(row[3 * x : 3 * x + 3])

    def test_triangles_sharing_an_edge_leave_no_seam(self):
        canvas = radar_map.Canvas(4, 4, (0, 0, 0))
        canvas.fill([(0, 0), (4, 0), (4, 4)], (200, 100, 50))
        canvas.fill([(0, 0), (4, 4), (0, 4)], (200, 100, 50))
        self.assertEqual(
            {self.pixel(canvas, x, y) for x in range(4) for y in range(4)}, {(200, 100, 50)}
        )

    def test_an_edge_through_a_pixel_shades_it_once_by_coverage(self):
        canvas = radar_map.Canvas(3, 1, (0, 0, 0))
        canvas.fill([(0, 0), (1.5, 0), (1.5, 1), (0, 1)], (200, 200, 200))
        canvas.fill([(0, 0), (1.5, 0), (1.5, 1), (0, 1)], (200, 200, 200))  # again: no darker edge
        self.assertEqual(
            [self.pixel(canvas, x, 0) for x in range(3)], [(200,) * 3, (100,) * 3, (0,) * 3]
        )

    def test_a_sample_is_inside_when_its_centre_is(self):
        canvas = radar_map.Canvas(3, 1, (0, 0, 0))
        canvas.fill([(0.5, 0), (3, 0), (3, 1), (0.5, 1)], (200, 200, 200))
        self.assertEqual(self.pixel(canvas, 0, 0), (100,) * 3)

    def test_png_is_the_canvas_size(self):
        data = radar_map.Canvas(5, 3, (1, 2, 3)).png()
        self.assertEqual(data[:8], b"\x89PNG\r\n\x1a\n")
        self.assertEqual(struct.unpack(">II", data[16:24]), (5, 3))


class WallsTest(unittest.TestCase):
    """Walls where a floor ends, none between its own triangles or under a higher floor."""

    def test_a_square_is_walled_on_its_four_sides_only(self):
        pieces = radar_map.walls(square(0, 0, 400, 0))
        self.assertAlmostEqual(wall_length(pieces), 1600)
        self.assertFalse(any(over for *_, over in pieces))
        for start, end, _, _ in pieces:  # never the diagonal
            self.assertTrue(start[0] == end[0] or start[1] == end[1])

    def test_a_bridge_hides_the_floor_below_and_is_cased_over_it(self):
        lower = square(0, 0, 400, 0)
        bridge = strip(-100, 500, 160, 240, 700)
        pieces = radar_map.walls(lower + bridge)
        on_square = [
            (start, end, n, over)
            for start, end, n, over in pieces
            if (start[0] == end[0] and start[0] in (0, 400))
            or (start[1] == end[1] and start[1] in (0, 400))
        ]
        # The square loses the 80 of its two sides that the bridge covers: 1600 - 2 * 80.
        self.assertAlmostEqual(wall_length(on_square), 1440)
        # The bridge's long sides are over the square for 400 of their 600 each.
        self.assertAlmostEqual(wall_length(pieces, over_lower=True), 800)
        self.assertAlmostEqual(wall_length(pieces, over_lower=False), 1440 + 2 * 200 + 2 * 80)

    def test_a_sliver_beside_a_wall_leaves_no_break_in_it(self):
        # A 20-wide floor against the square's left side: too narrow to be a way through.
        pieces = radar_map.walls(square(0, 0, 400, 0) + strip(-30, 0, 200, 220, 0))
        left = [p for p in pieces if p[0][0] == p[1][0] == 0]
        self.assertAlmostEqual(wall_length(left), 400)

    def test_a_floor_continues_across_another_section(self):
        pieces = radar_map.walls(square(0, 0, 400, 0) + square(400, 0, 400, 100))
        self.assertAlmostEqual(wall_length(pieces), 2 * 800 + 2 * 400)


class CloseRunsTest(unittest.TestCase):
    """Breaks and stubs no longer than _SHORT_RUN on one edge (steps of _STEP = 20)."""

    def test_closes_a_short_break(self):
        states = [True] * 5 + [None] * 2 + [True] * 5
        self.assertEqual(radar_map.close_runs(states), [True] * 12)

    def test_keeps_a_way_through(self):
        states = [True] * 5 + [None] * 3 + [True] * 5
        self.assertEqual(radar_map.close_runs(states), states)

    def test_drops_a_stub_at_an_edge_end(self):
        states = [False] * 2 + [None] * 10
        self.assertEqual(radar_map.close_runs(states), [None] * 12)

    def test_keeps_an_end_beside_another_kind_of_wall(self):
        states = [True] * 2 + [False] * 10
        self.assertEqual(radar_map.close_runs(states), states)

    def test_keeps_a_short_edge_that_is_all_wall(self):
        self.assertEqual(radar_map.close_runs([False]), [False])


class DoorTest(unittest.TestCase):
    """A door's hinge is at one side of its gap; it is drawn at the gap's middle."""

    def corridor(self):
        # A passage along X, its floor from Y 0 to 120.
        return radar_map.Floors([t for _, t in strip(-500, 500, 0, 120, 0)])

    def test_moves_a_door_from_its_hinge_to_its_gap(self):
        door = {"kind": "door", "actor": "Door", "at": (0.0, 0.0), "height": 50.0, "yaw": 90.0}
        self.assertEqual(radar_map.place_doors([door], self.corridor()), [])
        self.assertAlmostEqual(door["at"][0], 0.0)
        self.assertAlmostEqual(door["at"][1], 60.0)
        self.assertEqual(door["gap"], [60, 130])

    def test_lists_a_door_with_no_floor_at_its_height(self):
        door = {"kind": "door", "actor": "High", "at": (0.0, 0.0), "height": 5000.0, "yaw": 90.0}
        self.assertEqual(radar_map.place_doors([door], self.corridor()), ["High"])
        self.assertEqual(door["at"], (0.0, 0.0))


def area(directory, markers=""):
    """A made-up census and area: a 1000 square floor, a Mistle, a door, a ladder, two checks."""
    census = directory / "census"
    census.mkdir()
    triangles = [t for _, t in square(-500, -500, 1000, 40100)]
    (census / "radar.jsonl").write_text(
        json.dumps({"asset": "x", "object": "SM_Radar_AssetLayout_Test", "triangles": triangles})
        + "\n"
    )
    actors = [
        {
            "map": MAP,
            "actor": "Item_A",
            "classes": ["FieldTriggerItemBase"],
            "location": [100, 200, 100],
        },
        {"map": MAP, "actor": "BossArea", "classes": ["BossAreaBase"], "location": [0, 0, 100]},
        {
            "map": MAP,
            "actor": "CheckPoint",
            "classes": ["CheckPointBase"],
            "location": [-200, 0, 100],
        },
    ]
    (census / "actors.jsonl").write_text("".join(json.dumps(row) + "\n" for row in actors))
    features = [
        {
            "map": MAP,
            "actor": "Door",
            "classes": ["SingleDoorBase"],
            "location": [300, -500, 100],
            "rotation": [0, 90, 0],
            "attached": False,
        },
        {
            "map": MAP,
            "actor": "Ladder",
            "classes": ["LadderBase"],
            "location": [0, 300, 100],
            "rotation": [0, 0, 0],
            "attached": False,
        },
        {
            "map": MAP,
            "actor": "Mist",
            "classes": ["MistWallBase"],
            "location": [0, 0, 100],
            "rotation": [0, 0, 0],
            "attached": True,
        },
    ]
    (census / "features.jsonl").write_text("".join(json.dumps(row) + "\n" for row in features))
    catalog = directory / "catalog.json"
    catalog.write_text(
        json.dumps(
            {
                "locations": [
                    {"key": "item_a", "region": "test", "game_key": "St02_Underpass_GameBP.Item_A"},
                    {"key": "boss", "region": "test", "game_key": "Boss_Test"},
                    {"key": "elsewhere", "region": "other", "game_key": "Nowhere.Actor"},
                ]
            }
        )
    )
    config = directory / "test.toml"
    config.write_text(
        'name = "test"\nversion = 3\nregion = "test"\nmeshes = ["SM_Radar_AssetLayout_Test"]\n'
        'maps = ["St02_Underpass_GameBP"]\nlevel_offset = [0, 0, 40000]\nrotation = 0\n'
        "height = 120\npadding = 10\nlocation_size = 30\n"
        '[markers.boss]\nactor = "St02_Underpass_GameBP.BossArea"\nshift = [0, 100]\n' + markers
    )
    return census, config, catalog


class BuildTest(unittest.TestCase):
    """An area from a census: its image, markers, features and bundle."""

    def setUp(self):
        self.directory = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.directory)

    def test_places_markers_and_features(self):
        census, config, catalog = area(self.directory)
        _, png, entry = radar_map.build(census, config, catalog, "Test 1.0")
        # 1000 units in 100 pixels: X 500 is the top, Y -500 the left, both at the padding.
        self.assertEqual((entry["width"], entry["height"]), (120, 120))
        self.assertEqual(struct.unpack(">II", png[16:24]), (120, 120))
        self.assertEqual(entry["markers"], {"item_a": [80, 50], "boss": [70, 60]})
        self.assertEqual(entry["source"]["features"], ["Door", "Ladder", "CheckPoint"])
        # The hinge at the floor's edge (Y -500) opens along +Y: the gap runs to the reach.
        self.assertEqual(entry["source"]["doors"], {"Door": [150, 310]})
        self.assertEqual(entry["source"]["unplaced_doors"], [])
        self.assertEqual(entry["source"]["triangles"], 2)

    def test_rejects_an_adjustment_for_no_check(self):
        census, config, catalog = area(self.directory, "[markers.ghost]\nshift = [1, 1]\n")
        with self.assertRaisesRegex(ValueError, "ghost"):
            radar_map.build(census, config, catalog, "Test 1.0")

    def test_rejects_a_missing_mesh(self):
        census, config, catalog = area(self.directory)
        config.write_text(config.read_text().replace('"SM_Radar_AssetLayout_Test"', '"Gone"'))
        with self.assertRaisesRegex(ValueError, "Gone"):
            radar_map.build(census, config, catalog, "Test 1.0")

    def test_requires_the_build(self):
        census, config, catalog = area(self.directory)
        with mock.patch("sys.stderr", io.StringIO()), self.assertRaises(SystemExit):
            radar_map.main(
                [
                    "--census",
                    str(census),
                    "--catalog",
                    str(catalog),
                    "--config",
                    str(config),
                    "--build",
                    " ",
                    "--output",
                    str(self.directory / "out"),
                ]
            )
        self.assertFalse((self.directory / "out").exists())

    def test_bad_input_ends_with_a_message_and_no_output(self):
        census, config, catalog = area(self.directory)
        mesh = config.read_text().replace('"SM_Radar_AssetLayout_Test"', '"Gone"')
        cases = {
            "the census has no radar mesh Gone": (census, mesh),
            "No such file": (self.directory / "nowhere", config.read_text()),
            "rotation 45": (census, config.read_text().replace("rotation = 0", "rotation = 45")),
            "'region'": (census, config.read_text().replace('region = "test"\n', "")),
            "Invalid value": (census, config.read_text() + "broken = [\n"),
        }
        for message, (folder, text) in cases.items():
            with self.subTest(message):
                config.write_text(text)
                output = self.directory / "out"
                errors = io.StringIO()
                with mock.patch("sys.stderr", errors), self.assertRaises(SystemExit) as stop:
                    radar_map.main(
                        [
                            "--census",
                            str(folder),
                            "--catalog",
                            str(catalog),
                            "--config",
                            str(config),
                            "--build",
                            "Test 1.0",
                            "--output",
                            str(output),
                        ]
                    )
                self.assertEqual(stop.exception.code, 1)
                self.assertIn("radar_map.py: ", errors.getvalue())
                self.assertIn(message, errors.getvalue())
                self.assertNotIn("Traceback", errors.getvalue())
                self.assertFalse(output.exists())

    def test_bundle_is_checksummed_and_repeatable(self):
        census, config, catalog = area(self.directory)
        output = self.directory / "out"
        arguments = [
            "--census",
            str(census),
            "--catalog",
            str(catalog),
            "--config",
            str(config),
            "--build",
            "Test 1.0",
            "--output",
            str(output),
        ]
        with mock.patch("sys.stdout", io.StringIO()):
            radar_map.main(arguments)
            first = (output / "code-vein-poptracker-maps-test-3.zip").read_bytes()
            radar_map.main(arguments)
        self.assertEqual((output / "code-vein-poptracker-maps-test-3.zip").read_bytes(), first)
        with zipfile.ZipFile(io.BytesIO(first)) as archive:
            self.assertEqual(archive.namelist(), ["bundle.json", "images/test.png"])
            manifest = json.loads(archive.read("bundle.json"))
            image = archive.read("images/test.png")
        self.assertEqual(manifest["format"], radar_map.BUNDLE_FORMAT)
        self.assertEqual(manifest["version"], "test-3")
        self.assertEqual(manifest["files"], {"images/test.png": hashlib.sha256(image).hexdigest()})
        self.assertIn("not a verified permission", manifest["provenance"])
        self.assertEqual(manifest["maps"]["test"]["source"]["build"], "Test 1.0")


if __name__ == "__main__":
    unittest.main()
