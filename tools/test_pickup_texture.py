"""Pickup texture package checks with the repository's own pak and package readers.

The expectations come from outside the writer: the cooked format as the game's 105 stock
single-mip PF_B8G8R8A8 UI textures use it, their name hashes, and the libpng surface
(research/native-ui.md, "A texture package"; assets/README.md).
"""

import hashlib
import io
from pathlib import Path
import struct
import tempfile
import unittest

import pickup_texture
from story_audit_kismet import Package
from story_audit_pak import Pak
from story_audit_pak import read_string

_TAG = b"\xc1\x83\x2a\x9e"


def _surface():
    # A deterministic stand-in with distinct bytes in every channel, including alpha.
    return bytes((index * 7 + index // 2048) & 0xFF for index in range(512 * 512 * 4))


def texture_problem(uasset, uexp):
    """Return the first way the pair differs from a cooked one-mip BGRA8 texture, or None."""
    package = Package(uasset)
    header = package.header_size
    if header != len(uasset):
        return "header size"
    if uexp[-4:] != _TAG:
        return "uexp tail tag"
    if len(package.exports) != 1:
        return "export count"
    export = package.exports[0]
    if package.reference(export.class_index) != "Texture2D":
        return "export class"
    if export.offset != header or export.size != len(uexp) - 4:
        return "export range"
    body = uexp[: export.size]
    offset = package.skip_properties(body)
    if struct.unpack_from("<iHHi", body, offset) != (0, 1, 1, 1):
        return "object guid, strip flags or cooked flag"
    offset += 12
    pixel_format = package.name(body, offset)
    if pixel_format != "PF_B8G8R8A8":
        return "pixel format name"
    (skip,) = struct.unpack_from("<i", body, offset + 8)
    width, height, slices = struct.unpack_from("<iii", body, offset + 12)
    text, offset = read_string(body, offset + 24)
    if text != pixel_format:
        return "format string"
    if struct.unpack_from("<iii", body, offset) != (0, 1, 1) or slices != 1:
        return "mips"
    flags, count, on_disk, payload = struct.unpack_from("<Iiiq", body, offset + 12)
    offset += 32
    if flags != 0x48:
        return "bulk flags"
    if not count == on_disk == width * height * 4:
        return "bulk size"
    if payload != header + offset:
        return "payload offset"
    offset += on_disk
    if struct.unpack_from("<ii", body, offset) != (width, height):
        return "trailing size"
    offset += 8
    if skip != header + offset:
        return "skip offset"
    if package.name(body, offset) != "None" or offset + 8 != len(body):
        return "platform end"
    return None


def pixels(uexp, size):
    start = uexp.index(struct.pack("<Iii", 0x48, size, size)) + 20
    return uexp[start : start + size]


class PickupTextureTest(unittest.TestCase):
    def setUp(self):
        self.surface = _surface()
        self.uasset, self.uexp = pickup_texture.package(self.surface)

    def test_name_hashes_match_cooked_name_tables(self):
        # From the name table of Steam 1.53.93354's T_Radar_HiliteFocused (one of the 105).
        for name, hashes in {
            "None": (0x03F4, 0x0DC5),
            "Texture2D": (0xFDFE, 0xD140),
            "/Script/Engine": (0x4086, 0x4985),
            "TEXTUREGROUP_UI": (0x2AA6, 0xEA05),
        }.items():
            with self.subTest(name=name):
                got = (pickup_texture.non_case_hash(name), pickup_texture.case_hash(name))
                self.assertEqual(got, hashes)

    def test_package_reads_as_a_stock_shaped_texture(self):
        package = Package(self.uasset)
        self.assertIsNone(texture_problem(self.uasset, self.uexp))
        self.assertEqual(
            package.imports,
            [("Texture2D", -2), ("/Script/Engine", 0), ("Default__Texture2D", -2)],
        )
        self.assertEqual(package.exports[0].name, "T_Archipelago")
        self.assertIn("/Game/CodeVeinAP/T_Archipelago", package.names)
        self.assertEqual(struct.unpack_from("<iiii", self.uasset, 4), (-7, 0, 0, 0))
        self.assertEqual(pixels(self.uexp, len(self.surface)), self.surface)

    def test_checker_rejects_each_broken_field(self):
        bulk = self.uexp.index(struct.pack("<Iii", 0x48, len(self.surface), len(self.surface)))
        size = len(self.uexp) - 4 - 8 - 8
        cases = {
            "payload offset": (bulk + 12, "<q", 1),
            "bulk size": (bulk + 4, "<i", -4),
            "bulk flags": (bulk, "<I", -0x40),
            "trailing size": (size, "<i", -1),
        }
        for problem, (offset, layout, delta) in cases.items():
            with self.subTest(problem=problem):
                broken = bytearray(self.uexp)
                (value,) = struct.unpack_from(layout, broken, offset)
                struct.pack_into(layout, broken, offset, value + delta)
                self.assertEqual(texture_problem(self.uasset, bytes(broken)), problem)
        broken = bytearray(self.uexp)
        broken[-1] ^= 1
        self.assertEqual(texture_problem(self.uasset, bytes(broken)), "uexp tail tag")
        name = self.uexp.index(b"PF_B8G8R8A8\0")
        broken = bytearray(self.uexp)
        broken[name + 3] = ord("X")
        self.assertEqual(texture_problem(self.uasset, bytes(broken)), "format string")

    def test_package_refuses_a_surface_of_another_size(self):
        with self.assertRaises(ValueError):
            pickup_texture.package(self.surface[:-4])

    def test_pak_index_and_entries_verify(self):
        files = [
            ("CodeVeinAP/T_Archipelago.uasset", self.uasset),
            ("CodeVeinAP/T_Archipelago.uexp", self.uexp),
        ]
        data = pickup_texture.pak(files)
        archive = Pak(io.BytesIO(data))
        self.assertEqual(
            list(archive.entries),
            [
                "CodeVein/Content/CodeVeinAP/T_Archipelago.uasset",
                "CodeVein/Content/CodeVeinAP/T_Archipelago.uexp",
            ],
        )
        for (_, contents), entry in zip(files, archive.entries.values()):
            self.assertEqual(archive.read(entry), contents)
            header = data[entry.offset : entry.offset + 53]
            self.assertEqual(
                struct.unpack_from("<qqqi", header), (0, len(contents), len(contents), 0)
            )
            self.assertEqual(header[28:48], hashlib.sha1(contents).digest())
        index_size = struct.unpack_from("<q", data, len(data) - 28)[0]
        index = data[archive.index_offset : archive.index_offset + index_size]
        self.assertEqual(data[-20:], hashlib.sha1(index).digest())

    def test_build_needs_the_checked_surface_and_ships_the_license(self):
        with tempfile.TemporaryDirectory() as folder:
            stage, output = Path(folder) / "stage", Path(folder) / "out"
            stage.mkdir()
            (stage / "LICENSE").write_text("MIT\n")
            (stage / "T_Archipelago.bgra").write_bytes(self.surface)
            with self.assertRaises(ValueError):
                pickup_texture.build(stage, output)
            self.assertFalse(output.exists())


if __name__ == "__main__":
    unittest.main()
