"""Exercise the static audit on handmade UE 4.18 package and v4 pak bytes."""

from pathlib import Path
import struct
import tempfile
import unittest
import zlib

from story_audit import audit


def fstring(text):
    data = text.encode("ascii") + b"\0"
    return struct.pack("<i", len(data)) + data


def package(script):
    """One exported function, with a native function and its owner as imports."""
    names = [
        "None",
        "Class",
        "Function",
        "AppSaveManager",
        "SetGameProgress",
        "SampleScript",
        "Package",
    ]
    name_table = b"".join(fstring(name) + bytes(4) for name in names)
    name_offset = 68
    import_offset = name_offset + len(name_table)
    imports = b"".join(
        struct.pack("<7i", 6, 0, cls, 0, outer, name, 0)
        for cls, outer, name in (
            (1, 0, 2),  # UFunction export class
            (1, 0, 3),  # AppSaveManager
            (2, -2, 4),  # native function owned by AppSaveManager
        )
    )
    export_offset = import_offset + len(imports)
    header_size = export_offset + 104
    body = bytes(20) + struct.pack("<ii", len(script) + 4, len(script)) + script
    summary = struct.pack(
        "<I16i",
        0x9E2A83C1,
        -7,
        0,
        0,
        0,
        0,
        header_size,
        0,
        0,
        len(names),
        name_offset,
        0,
        0,
        1,
        export_offset,
        3,
        import_offset,
    )
    export = struct.pack("<7iqq", -1, 0, 0, 0, 5, 0, 0, len(body), header_size) + bytes(60)
    return summary + name_table + imports + export, body


def write_pak(path, files, compressed=False):
    data = bytearray()
    index = bytearray(fstring("../../../") + struct.pack("<i", len(files)))
    for name, payload in files.items():
        encoded = zlib.compress(payload) if compressed else payload
        entry = struct.pack("<qqqi", len(data), len(encoded), len(payload), int(compressed))
        entry += bytes(20)
        if compressed:
            start = len(data) + 73
            entry += struct.pack("<iqq", 1, start, start + len(encoded))
        entry += struct.pack("<BI", 0, len(payload))
        data.extend(entry + encoded)
        index.extend(fstring(name) + entry)
    footer = struct.pack("<BIiQQ", 0, 0x5A6F12E1, 4, len(data), len(index)) + bytes(20)
    path.write_bytes(data + index + footer)


def setter(symbol, flag):
    # EX_CallMath / import -3, EX_StringConst, EX_Self, EX_True or EX_False, EX_EndFunctionParms.
    return b"\x68\xfd\xff\xff\xff\x1f" + symbol + b"\0\x17" + flag + b"\x16"


class StoryAuditTest(unittest.TestCase):
    ASSET = "CodeVein/Content/TestScene.uasset"
    SIDECAR = "CodeVein/Content/TestScene.uexp"

    def test_patch_sidecar_supplies_the_ordered_call_operands(self):
        base, base_data = package(setter(b"Base_", b"\x27") + b"\x53")
        _, patch_data = package(setter(b"Patch", b"\x28") + b"\x53")
        with tempfile.TemporaryDirectory() as directory:
            paks = Path(directory)
            write_pak(paks / "test.pak", {self.ASSET: base, self.SIDECAR: base_data})
            write_pak(paks / "test_0_P.pak", {self.SIDECAR: patch_data}, compressed=True)
            report = audit(paks)
        scene = report["assets"][self.ASSET]
        self.assertEqual(scene["export_pak"], "test_0_P.pak")
        self.assertEqual(scene["gaps"], [])
        self.assertEqual(len(scene["calls"]), 1)
        call = scene["calls"][0]
        self.assertEqual(call["callee"], "AppSaveManager.SetGameProgress")
        self.assertEqual(call["package_byte"], len(base) + 28)
        self.assertEqual(
            [(arg["parameter"], arg["expression"]) for arg in call["arguments"]],
            [("Symbol", '"Patch"'), ("WorldContextObject", "self"), ("Flag", "false")],
        )

    def test_negative_stored_size_is_reported_as_a_range_error(self):
        with tempfile.TemporaryDirectory() as directory:
            paks = Path(directory)
            path = paks / "test.pak"
            payload = b"placeholder"
            write_pak(path, {self.ASSET: payload})
            data = bytearray(path.read_bytes())
            index_start = 53 + len(payload)
            entry = index_start + len(fstring("../../../")) + 4 + len(fstring(self.ASSET))
            struct.pack_into("<q", data, entry + 16, -1)
            path.write_bytes(data)
            report = audit(paks)
        self.assertEqual(
            report["assets"][self.ASSET]["gaps"], [{"error": "invalid stored entry range"}]
        )

    def test_unknown_opcode_keeps_prior_calls_and_marks_later_candidates(self):
        script = setter(b"First", b"\x27") + b"\xff" + setter(b"Later", b"\x28") + b"\x53"
        header, body = package(script)
        with tempfile.TemporaryDirectory() as directory:
            paks = Path(directory)
            write_pak(paks / "test.pak", {self.ASSET: header, self.SIDECAR: body})
            report = audit(paks)
        scene = report["assets"][self.ASSET]
        self.assertEqual(len(scene["calls"]), 1)
        self.assertEqual(scene["calls"][0]["arguments"][0]["expression"], '"First"')
        self.assertIn("unknown opcode 0xff", scene["gaps"][0]["error"])
        self.assertEqual(scene["functions_decoded"], 0)
        self.assertEqual(len(scene["unconfirmed"]), 1)
        self.assertEqual(scene["unconfirmed"][0]["callee"], "AppSaveManager.SetGameProgress")


if __name__ == "__main__":
    unittest.main()
