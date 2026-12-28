"""Draws a tracker map from the in-game map's meshes and writes the map bundle (#129).

The game's map screen draws each area from SM_Radar_AssetLayout_* meshes, placed in world
coordinates. This draws them from above as a dark floor plan: floors shaded by height, slopes and
stairs striped across the climb, walls where a floor ends, and the placed Mistles, doors and
ladders from the census. It places each check's marker at its actor (plus the area's reviewed
adjustments) and writes the image and the markers into a versioned bundle with each file's
SHA-256, which poptracker/package.py checks and packages on a machine without the game.

Reads the census (task census-extract: actors.jsonl, radar.jsonl, features.jsonl), an area's
configuration (poptracker/maps/*.toml) and data/catalog.json; writes only under its output folder.
Checked on Steam 1.53.93354.
"""

import argparse
import hashlib
import io
import json
import math
from pathlib import Path
import struct
import sys
import tomllib
import zipfile
import zlib

ROOT = Path(__file__).resolve().parent.parent

# The bundle's layout; poptracker/package.py accepts only this one.
BUNDLE_FORMAT = 1

# The image is drawn this many times larger in each direction, opaque and without anti-aliasing,
# then averaged down: every shape's edge is anti-aliased once, so joins and neighbours show no seam
# or doubled edge.
_SUPERSAMPLE = 4

# The image height the style's sizes are given for; a taller image scales them all alike.
_REFERENCE_HEIGHT = 1300

# Two floors whose heights at a point differ by less than this are one floor, in world units
# (centimetres): the meshes' own steps are within it, a bridge over a passage is not (#129: the
# Underground's overlapping floors are 700 to 900 apart).
_SAME_FLOOR = 250

# How far from its hinge a door's gap is looked for, in world units.
_DOOR_REACH = 300

# A triangle that climbs more than this per unit across is a slope or stairs.
_SLOPE = 0.2

_STYLE = {
    "background": (16, 20, 23),
    "floor_low": (52, 60, 66),
    "floor_high": (96, 108, 116),
    "stripe": (0.8, 1.6, 6.0),  # stair stripes: darkening, width and period in pixels
    "wall": (178, 192, 200),
    "wall_width": 2.0,
    "casing": (16, 20, 23),
    "casing_width": 7.0,
    "mistle": (226, 186, 92),
    "passage": (236, 230, 214),  # doors and ladders, told apart by shape
}


class Canvas:
    """An RGB image drawn _SUPERSAMPLE times larger with opaque convex polygons, averaged down.

    Coordinates are the final image's pixels. A pixel of the large image is a polygon's if its
    centre is inside (left and top edges in, right and bottom out), so polygons that share an edge
    tile it without a gap or an overlap.
    """

    def __init__(self, width, height, color, supersample=_SUPERSAMPLE):
        self.width = width
        self.height = height
        self.factor = supersample
        wide = width * supersample
        self.planes = [
            [bytearray(bytes((channel,)) * wide) for _ in range(height * supersample)]
            for channel in color
        ]

    def fill(self, polygon, color, pattern=None):
        """Paints a convex polygon.

        pattern(x, y), in the final image's pixels, may give each pixel's color instead.
        """
        k = self.factor
        for row, start, end in _spans(
            [(x * k, y * k) for x, y in polygon], self.width * k, self.height * k
        ):
            if pattern is None:
                for plane, channel in zip(self.planes, color):
                    plane[row][start:end] = bytes((channel,)) * (end - start)
                continue
            colors = [pattern((x + 0.5) / k, (row + 0.5) / k) for x in range(start, end)]
            for index, plane in enumerate(self.planes):
                plane[row][start:end] = bytes(c[index] for c in colors)

    def line(self, start, end, width, color):
        """A segment with round ends: a quad and a disc at each end."""
        (ax, ay), (bx, by) = start, end
        length = math.hypot(bx - ax, by - ay)
        if length > 1e-9:
            nx, ny = -(by - ay) / length * width / 2, (bx - ax) / length * width / 2
            self.fill(
                [(ax + nx, ay + ny), (bx + nx, by + ny), (bx - nx, by - ny), (ax - nx, ay - ny)],
                color,
            )
        for x, y in (start, end):
            self.fill(_disc(x, y, width / 2), color)

    def pixels(self):
        """The final image's rows as RGB bytes: each pixel the mean of its k x k samples."""
        k = self.factor
        mean = bytes(round(total / (k * k)) for total in range(255 * k * k + 1))
        rows = []
        for top in range(0, self.height * k, k):
            row = bytearray(3 * self.width)
            for index, plane in enumerate(self.planes):
                columns = list(map(sum, zip(*plane[top : top + k])))
                totals = map(sum, zip(*(columns[offset::k] for offset in range(k))))
                row[index::3] = bytes(map(mean.__getitem__, totals))
            rows.append(bytes(row))
        return rows

    def png(self):
        """The image as PNG bytes (8-bit RGB, no filter)."""
        raw = b"".join(b"\0" + row for row in self.pixels())
        header = struct.pack(">IIBBBBB", self.width, self.height, 8, 2, 0, 0, 0)
        return b"\x89PNG\r\n\x1a\n" + b"".join(
            _chunk(kind, data)
            for kind, data in ((b"IHDR", header), (b"IDAT", zlib.compress(raw, 9)), (b"IEND", b""))
        )


def _spans(polygon, width, height):
    """The rows of a convex polygon.

    Yields (row, first pixel, end) with the pixels whose centres it holds.
    """
    top = max(0, math.ceil(min(y for _, y in polygon) - 0.5))
    bottom = min(height, math.ceil(max(y for _, y in polygon) - 0.5))
    edges = list(zip(polygon, polygon[1:] + polygon[:1]))
    for row in range(top, bottom):
        y = row + 0.5
        crossings = [
            ax + (y - ay) * (bx - ax) / (by - ay)
            for (ax, ay), (bx, by) in edges
            if (ay <= y < by) or (by <= y < ay)
        ]
        if len(crossings) < 2:
            continue
        start = max(0, math.ceil(min(crossings) - 0.5))
        end = min(width, math.ceil(max(crossings) - 0.5))
        if start < end:
            yield row, start, end


def _chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


def _disc(x, y, radius, sides=24):
    return [
        (
            x + radius * math.cos(2 * math.pi * i / sides),
            y + radius * math.sin(2 * math.pi * i / sides),
        )
        for i in range(sides)
    ]


class Projection:
    """World X and Y to image pixels: seen from above (+Z), turned on screen, scaled to fit.

    At rotation 0, +X is up and +Y right (Unreal's axes are left-handed, so this is no mirror);
    each 90 degrees turns the map clockwise.
    """

    def __init__(self, points, rotation, height, padding):
        if rotation % 90:
            raise ValueError(f"rotation {rotation}: only multiples of 90 degrees")
        self.turns = rotation // 90 % 4
        turned = [self._turn(x, y) for x, y in points]
        self.left = min(u for u, _ in turned)
        self.top = min(v for _, v in turned)
        span_u = max(u for u, _ in turned) - self.left
        span_v = max(v for _, v in turned) - self.top
        self.padding = padding
        self.scale = (height - 2 * padding) / span_v
        self.width = math.ceil(span_u * self.scale + 2 * padding)
        self.height = height

    def _turn(self, x, y):
        u, v = y, -x
        for _ in range(self.turns):
            u, v = -v, u
        return u, v

    def __call__(self, x, y):
        u, v = self._turn(x, y)
        return (u - self.left) * self.scale + self.padding, (
            v - self.top
        ) * self.scale + self.padding

    def angle(self, yaw):
        """A direction in the world (yaw in degrees, 0 along +X) as an angle on the image."""
        u, v = self._turn(math.cos(math.radians(yaw)), math.sin(math.radians(yaw)))
        return math.atan2(v, u)


def read_lines(path):
    with open(path, encoding="utf-8") as lines:
        return [json.loads(line) for line in lines if line.strip()]


def map_name(asset_path):
    """CodeVein/Content/.../St02_Underpass_GameBP.umap is St02_Underpass_GameBP."""
    return asset_path.rsplit("/", 1)[-1].split(".")[0]


def load_triangles(radar, meshes):
    found = {row["object"]: row["triangles"] for row in radar if row["object"] in meshes}
    missing = [mesh for mesh in meshes if mesh not in found]
    if missing:
        raise ValueError("the census has no radar mesh " + ", ".join(missing))
    return [
        (mesh, [tuple(corner) for corner in triangle])
        for mesh in meshes
        for triangle in found[mesh]
    ]


class Floors:
    """The triangles of an area, found by place: which floors are at a point, and how high."""

    _CELL = 500.0

    def __init__(self, triangles):
        self.triangles = triangles
        self.cells = {}
        for index, triangle in enumerate(triangles):
            xs, ys = [c[0] for c in triangle], [c[1] for c in triangle]
            for i in range(self._cell(min(xs)), self._cell(max(xs)) + 1):
                for j in range(self._cell(min(ys)), self._cell(max(ys)) + 1):
                    self.cells.setdefault((i, j), []).append(index)

    def _cell(self, value):
        return math.floor(value / self._CELL)

    def heights(self, point):
        """The height of each floor at the point."""
        cell = (self._cell(point[0]), self._cell(point[1]))
        return [
            _height_at(point, self.triangles[index])
            for index in self.cells.get(cell, [])
            if _inside(point, self.triangles[index])
        ]


def _inside(point, triangle):
    (x, y), ((ax, ay, _), (bx, by, _), (cx, cy, _)) = point, triangle
    d1 = (x - bx) * (ay - by) - (ax - bx) * (y - by)
    d2 = (x - cx) * (by - cy) - (bx - cx) * (y - cy)
    d3 = (x - ax) * (cy - ay) - (cx - ax) * (y - ay)
    return not ((d1 < 0 or d2 < 0 or d3 < 0) and (d1 > 0 or d2 > 0 or d3 > 0))


def _height_at(point, triangle):
    (x, y), ((ax, ay, az), (bx, by, bz), (cx, cy, cz)) = point, triangle
    area = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
    if abs(area) < 1e-9:
        return (az + bz + cz) / 3
    a = ((by - cy) * (x - cx) + (cx - bx) * (y - cy)) / area
    b = ((cy - ay) * (x - cx) + (ax - cx) * (y - cy)) / area
    return a * az + b * bz + (1 - a - b) * cz


# How far past an edge, and how often along it, walls are tested (world units).
_BEYOND = 30.0
_STEP = 20.0
# A wall's break or stub at most this long, between runs of the other kind on one edge, is closed.
_SHORT_RUN = 40.0


def walls(triangles):
    """The walls: where a floor ends, as pieces (start, end, outward direction, over_lower).

    An edge two triangles share is inside a floor. Any other ends the floor where no floor at about
    its height continues just beyond: where another of the map's sections continues, it is no
    wall. The parts of a wall under a higher floor are left out; over_lower marks a wall above a
    lower floor (a bridge's edge), which gets a dark casing on its outer side.
    """
    plain = [triangle for _, triangle in triangles]
    floors = Floors(plain)
    shared = {}
    for triangle in plain:
        for a, b in zip(triangle, triangle[1:] + triangle[:1]):
            edge = frozenset((tuple(a), tuple(b)))
            shared[edge] = shared.get(edge, 0) + 1
    pieces = []
    for triangle in plain:
        centre = (sum(c[0] for c in triangle) / 3, sum(c[1] for c in triangle) / 3)
        for a, b in zip(triangle, triangle[1:] + triangle[:1]):
            if shared[frozenset((tuple(a), tuple(b)))] == 1:
                pieces += _wall_pieces(a, b, centre, floors)
    return pieces


def _wall_pieces(a, b, centre, floors):
    dx, dy = b[0] - a[0], b[1] - a[1]
    length = math.hypot(dx, dy)
    if length < 1e-6:
        return []
    nx, ny = -dy / length, dx / length
    if (centre[0] - (a[0] + b[0]) / 2) * nx + (centre[1] - (a[1] + b[1]) / 2) * ny > 0:
        nx, ny = -nx, -ny
    steps = max(1, math.ceil(length / _STEP))
    states = []
    for step in range(steps):
        t = (step + 0.5) / steps
        x, y, height = a[0] + dx * t, a[1] + dy * t, a[2] + (b[2] - a[2]) * t
        beyond = floors.heights((x + nx * _BEYOND, y + ny * _BEYOND))
        if any(abs(other - height) < _SAME_FLOOR for other in beyond):
            states.append(None)  # the floor goes on
        elif any(other > height + _SAME_FLOOR for other in floors.heights((x - nx, y - ny))):
            states.append(None)  # under a higher floor
        else:
            states.append(any(other < height - _SAME_FLOOR for other in beyond))
    states = close_runs(states)
    pieces, first = [], 0
    for step in range(1, steps + 1):
        if step == steps or states[step] != states[first]:
            if states[first] is not None:
                start, end = first / steps, step / steps
                pieces.append(
                    (
                        (a[0] + dx * start, a[1] + dy * start),
                        (a[0] + dx * end, a[1] + dy * end),
                        (nx, ny),
                        states[first],
                    )
                )
            first = step
    return pieces


def close_runs(states):
    """Drops a wall's breaks and stubs no longer than _SHORT_RUN within one edge.

    A gap that short is the meshes' overlap at a joint, not a way through, and a stub that short
    (between gaps, or at the edge's end beside one) is where an inner edge meets the outline.
    states: one per _STEP along the edge, None where the floor goes on, else whether the wall is
    over a lower floor.
    """
    shortest = max(1, round(_SHORT_RUN / _STEP))
    steps = len(states)
    runs, first = [], 0
    for step in range(1, steps + 1):
        if step == steps or states[step] != states[first]:
            runs.append([states[first], first, step])
            first = step
    last = len(runs) - 1
    for index, (state, first, end) in enumerate(runs):
        if last == 0 or end - first > shortest:
            continue
        if 0 < index < last and runs[index - 1][0] == runs[index + 1][0]:
            runs[index][0] = runs[index - 1][0]  # a break in a wall, or a stub in a gap
        elif (
            index in (0, last)
            and state is not None
            and runs[1 if index == 0 else last - 1][0] is None
        ):
            runs[index][0] = None  # a stub at the edge's end, beside floor that goes on
    return [state for state, first, end in runs for _ in range(first, end)]


def _climb(triangle):
    """The triangle's slope: rise per unit across and its uphill direction in X and Y."""
    (ax, ay, az), (bx, by, bz), (cx, cy, cz) = triangle
    ux, uy, uz = bx - ax, by - ay, bz - az
    vx, vy, vz = cx - ax, cy - ay, cz - az
    nx, ny, nz = uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx
    if abs(nz) < 1e-9:
        return 0.0, (0.0, 0.0)
    gx, gy = -nx / nz, -ny / nz
    return math.hypot(gx, gy), (gx, gy)


def render(triangles, features, projection, low, high):
    """Draws the floors from the lowest, then the walls and the features over them."""
    style = _STYLE
    size = projection.height / _REFERENCE_HEIGHT
    # A taller image needs fewer samples for the same edge, and wouldn't fit in memory with as many.
    supersample = min(_SUPERSAMPLE, max(2, round(_SUPERSAMPLE / size)))
    canvas = Canvas(projection.width, projection.height, style["background"], supersample)
    plain = [triangle for _, triangle in triangles]
    for triangle in sorted(plain, key=lambda t: sum(c[2] for c in t)):
        height = sum(c[2] for c in triangle) / 3
        shade = max(0.0, min(1.0, (height - low) / ((high - low) or 1)))
        color = tuple(
            round(a + (b - a) * shade) for a, b in zip(style["floor_low"], style["floor_high"])
        )
        points = [projection(x, y) for x, y, _ in triangle]
        canvas.fill(points, color, pattern=_stairs(triangle, projection, color, size))
    pieces = walls(triangles)
    casing = style["casing_width"] * size
    for start, end, (nx, ny), over_lower in pieces:
        if over_lower:
            a, b = projection(*start), projection(*end)
            ox, oy = projection(start[0] + nx, start[1] + ny)
            ux, uy = ox - a[0], oy - a[1]
            norm = math.hypot(ux, uy) or 1.0
            ux, uy = ux / norm * casing, uy / norm * casing
            canvas.fill([a, b, (b[0] + ux, b[1] + uy), (a[0] + ux, a[1] + uy)], style["casing"])
    for start, end, _, _ in pieces:
        canvas.line(projection(*start), projection(*end), style["wall_width"] * size, style["wall"])
    for feature in features:
        _draw_feature(canvas, feature, projection, size)
    return canvas


def _stairs(triangle, projection, color, size):
    """A stripe pattern across the climb for a slope or stairs, None for a floor.

    The direction is rounded to 15 degrees, so the triangles of one flight stripe alike.
    """
    rise, (gx, gy) = _climb(triangle)
    if rise < _SLOPE:
        return None
    ox, oy = projection(0.0, 0.0)
    ux, uy = projection(gx, gy)
    angle = round(math.atan2(uy - oy, ux - ox) / math.radians(15)) * math.radians(15)
    dx, dy = math.cos(angle), math.sin(angle)
    darkening, width, period = _STYLE["stripe"]
    dark = tuple(round(channel * darkening) for channel in color)
    width, period = width * size, period * size

    def pattern(x, y):
        return dark if (x * dx + y * dy) % period < width else color

    return pattern


def _draw_feature(canvas, feature, projection, size):
    """Draws a feature, each kind its own shape.

    A gold diamond for a Mistle, a bar with end stops across the passage for a door, an upright
    ladder for a ladder. Sizes are at _REFERENCE_HEIGHT.
    """
    x, y = projection(*feature["at"])
    dark, light = _STYLE["background"], _STYLE["passage"]
    if feature["kind"] == "mistle":
        canvas.fill(_disc(x, y, 21.0 * size, 4), dark)
        canvas.fill(_disc(x, y, 16.0 * size, 4), _STYLE["mistle"])
        return
    if feature["kind"] == "door":
        # The leaf spans the door's own X axis (its yaw): across the passage (#129, "Map
        # calibration").
        angle = projection.angle(feature["yaw"])
        along, across = (math.cos(angle), math.sin(angle)), (-math.sin(angle), math.cos(angle))
        canvas.fill(_box(x, y, along, across, 19.0 * size, 7.5 * size), dark)
        canvas.fill(_box(x, y, along, across, 15.0 * size, 2.8 * size), light)
        for end in (-1, 1):
            stop = (x + along[0] * 15.0 * size * end, y + along[1] * 15.0 * size * end)
            canvas.fill(_box(*stop, along, across, 2.6 * size, 6.5 * size), light)
        return
    # A ladder, upright whatever its facing: two rails and four rungs.
    canvas.fill(_box(x, y, (0, 1), (1, 0), 21.0 * size, 14.0 * size), dark)
    for side in (-9.0, 9.0):
        canvas.line(
            (x + side * size, y - 17.0 * size),
            (x + side * size, y + 17.0 * size),
            3.2 * size,
            light,
        )
    for step in (-12.0, -4.0, 4.0, 12.0):
        canvas.line(
            (x - 9.0 * size, y + step * size), (x + 9.0 * size, y + step * size), 2.6 * size, light
        )


def _box(x, y, along, across, half_long, half_short):
    return [
        (
            x + along[0] * a * half_long + across[0] * b * half_short,
            y + along[1] * a * half_long + across[1] * b * half_short,
        )
        for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1))
    ]


def placed(actors, features, config):
    """The area's Mistles, doors and ladders, in world coordinates.

    Each is the census's position plus the offset of the level it was streamed into.
    """
    offset = config["level_offset"]
    maps = set(config["maps"])
    found = []
    for row in actors:
        if map_name(row["map"]) in maps and "CheckPointBase" in row["classes"]:
            found.append(
                {"kind": "mistle", "actor": row["actor"], "location": row["location"], "yaw": 0.0}
            )
    for row in features:
        if map_name(row["map"]) not in maps or row["attached"]:
            continue  # an attached feature's place is its parent's (mist walls): not drawn
        classes = row["classes"]
        kind = (
            "door"
            if "SingleDoorBase" in classes
            else "ladder"
            if any("Ladder" in c for c in classes)
            else None
        )
        if kind:
            found.append(
                {
                    "kind": kind,
                    "actor": row["actor"],
                    "location": row["location"],
                    "yaw": row["rotation"][1],
                }
            )
    for feature in found:
        x, y, z = feature.pop("location")
        feature["at"] = (x + offset[0], y + offset[1])
        feature["height"] = z + offset[2]
    return sorted(found, key=lambda feature: (feature["kind"], feature["actor"]))


def place_doors(features, floors):
    """Moves each door from its hinge to the middle of its gap.

    A door's origin is its hinge, at one side of the gap, and its leaf spans its yaw (St02's six
    doors, checked by #129). The gap is the run of floor at the door's height on the line through
    the hinge along the yaw, nearest the hinge: the door is drawn at its middle. A door with no
    such run within _DOOR_REACH stays at its hinge and is listed as unplaced.
    """
    unplaced = []
    for feature in features:
        if feature["kind"] != "door":
            continue
        x, y = feature["at"]
        dx, dy = math.cos(math.radians(feature["yaw"])), math.sin(math.radians(feature["yaw"]))
        run = [
            t
            for t in range(-_DOOR_REACH, _DOOR_REACH + 1, 10)
            if any(
                abs(h - feature["height"]) < 300 for h in floors.heights((x + dx * t, y + dy * t))
            )
        ]
        nearest = min(run, key=abs, default=None)
        if nearest is None:
            unplaced.append(feature["actor"])
            continue
        low = high = nearest
        while low - 10 in run:
            low -= 10
        while high + 10 in run:
            high += 10
        middle = (low + high) / 2
        feature["at"] = (x + dx * middle, y + dy * middle)
        feature["gap"] = [round(middle), high - low + 10]
    return unplaced


def markers(catalog, actors, config, projection):
    """Each check's marker in image pixels: its actor's place plus the reviewed adjustment."""
    offset = config["level_offset"]
    by_key = {(map_name(row["map"]), row["actor"]): row for row in actors}
    adjustments = config.get("markers", {})
    found = {}
    for row in catalog["locations"]:
        if row["region"] != config["region"]:
            continue
        adjustment = adjustments.get(row["key"], {})
        # A boss's key names its fight, not an actor: the configuration names the place.
        placement = adjustment.get("actor", row["game_key"])
        census = by_key.get(tuple(placement.split(".", 1)))
        if census is None or census["location"] is None:
            raise ValueError(f"the census has no {placement} for " + row["key"])
        shift = adjustment.get("shift", [0, 0])
        x, y = projection(
            census["location"][0] + offset[0] + shift[0],
            census["location"][1] + offset[1] + shift[1],
        )
        found[row["key"]] = [round(x), round(y)]
    unknown = set(adjustments) - set(found)
    if unknown:
        raise ValueError("adjustments for no check of the area: " + ", ".join(sorted(unknown)))
    return found


def build(census, config_path, catalog_path, build_id):
    """The area's map: its PNG and its bundle entry."""
    config = tomllib.loads(config_path.read_text(encoding="utf-8"))
    triangles = load_triangles(read_lines(census / "radar.jsonl"), config["meshes"])
    actors = read_lines(census / "actors.jsonl")
    features = placed(actors, read_lines(census / "features.jsonl"), config)
    unplaced = place_doors(features, Floors([triangle for _, triangle in triangles]))
    projection = Projection(
        [(x, y) for _, triangle in triangles for x, y, _ in triangle],
        config["rotation"],
        config["height"],
        config["padding"],
    )
    heights = [corner[2] for _, triangle in triangles for corner in triangle]
    canvas = render(triangles, features, projection, min(heights), max(heights))
    catalog = json.loads(catalog_path.read_text(encoding="utf-8"))
    entry = {
        "img": "images/" + config["name"] + ".png",
        "width": projection.width,
        "height": projection.height,
        "location_size": config["location_size"],
        "markers": markers(catalog, actors, config, projection),
        "source": {
            "build": build_id,
            "meshes": config["meshes"],
            "triangles": len(triangles),
            "features": [feature["actor"] for feature in features],
            "doors": {f["actor"]: f.get("gap") for f in features if f["kind"] == "door"},
            "unplaced_doors": unplaced,
            "config_sha256": hashlib.sha256(config_path.read_bytes()).hexdigest(),
        },
    }
    return config, canvas.png(), entry


def write_bundle(output, version, maps):
    """Writes the bundle ZIP.

    It holds bundle.json (format, version, maps, each file's SHA-256) and the images. maps: name
    -> (png bytes, entry).
    """
    files = {entry["img"]: png for png, entry in maps.values()}
    manifest = {
        "format": BUNDLE_FORMAT,
        "version": version,
        "provenance": (
            "Drawn from the game's own map meshes and actor positions. Redistribution is a "
            "planning assumption of the project, not a verified permission (#129)."
        ),
        "maps": {name: entry for name, (_, entry) in maps.items()},
        "files": {path: hashlib.sha256(data).hexdigest() for path, data in files.items()},
    }
    output.parent.mkdir(parents=True, exist_ok=True)
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w", zipfile.ZIP_DEFLATED) as archive:
        entries = [("bundle.json", json.dumps(manifest, indent=1, sort_keys=True).encode())]
        for path, data in [*entries, *sorted(files.items())]:
            # A fixed date, so the same inputs give the same bundle, byte for byte.
            archive.writestr(
                zipfile.ZipInfo(path, (1980, 1, 1, 0, 0, 0)), data, zipfile.ZIP_DEFLATED
            )
    output.write_bytes(buffer.getvalue())
    return hashlib.sha256(buffer.getvalue()).hexdigest()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    parser.add_argument("--census", type=Path, default=ROOT / "local/census")
    parser.add_argument("--catalog", type=Path, default=ROOT / "data/catalog.json")
    parser.add_argument(
        "--config",
        type=Path,
        action="append",
        help="an area (default: every poptracker/maps/*.toml)",
    )
    parser.add_argument(
        "--build",
        help="the game build the census was read from (default: local/game/VERSION's first line)",
    )
    parser.add_argument("--output", type=Path, default=ROOT / "local/poptracker-maps")
    parser.add_argument(
        "--preview", action="store_true", help="also write each image beside the bundle"
    )
    args = parser.parse_args(argv)
    if args.build is None and (ROOT / "local/game/VERSION").exists():
        args.build = (ROOT / "local/game/VERSION").read_text(encoding="utf-8").partition("\n")[0]
    if not (args.build or "").strip():
        parser.error("no build: give --build or write local/game/VERSION (task game-copy)")
    configs = args.config or sorted((ROOT / "poptracker/maps").glob("*.toml"))
    maps, versions = {}, []
    try:
        for path in configs:
            config, png, entry = build(args.census, path, args.catalog, args.build.strip())
            maps[config["name"]] = (png, entry)
            versions.append(config["name"] + "-" + str(config["version"]))
        # Written only once every area is drawn: a failure leaves no partial output.
        version = "+".join(versions)
        bundle = args.output / f"code-vein-poptracker-maps-{version}.zip"
        digest = write_bundle(bundle, version, maps)
        if args.preview:
            for name, (png, _) in maps.items():
                (args.output / (name + ".png")).write_bytes(png)
    except (OSError, ValueError, KeyError, tomllib.TOMLDecodeError) as error:
        # A KeyError shows the missing key quoted: a malformed area file.
        parser.exit(1, f"radar_map.py: {error}\n")
    print(f"{bundle}\nsha256 {digest}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
