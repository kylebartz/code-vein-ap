"""Pickup import checks against upstream Git blobs and libpng (assets/README.md)."""

import hashlib
from pathlib import Path
import shutil
import tempfile
import unittest

import pickup_icon


class PickupIconTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.output = Path(folder.name) / "stage"
        self.source = shutil.copytree(
            Path(__file__).resolve().parents[1] / "assets" / "archipelago",
            Path(folder.name) / "inputs",
        )

    def test_import_matches_upstream_and_libpng(self):
        (self.source / "extra").write_bytes(b"unrelated")
        for name in ("LICENSE", "import.json"):
            path = self.source / name
            path.write_bytes(path.read_bytes().replace(b"\r\n", b"\n").replace(b"\n", b"\r\n"))
        pickup_icon.stage(self.source, self.output)
        pickup_icon.stage(self.source, self.output)

        expected = {
            "icon.png": "55b8e964106cde2f52839e9bb5cdcceb95e427dce00a71892b116c91118e9273",
            "LICENSE": "f66c14cec56600dec0a63c5dc14d9fe3dc4efbcdfbf34b100b6fcf1f1e3ded00",
            "T_Archipelago.bgra": (
                "9f80e79ac3099b1ab5016b83576bab0d702f23da833e646a4a18e09157782702"
            ),
        }
        self.assertEqual({p.name for p in self.output.iterdir()}, {*expected, "import.json"})
        for name, digest in expected.items():
            self.assertEqual(hashlib.sha256((self.output / name).read_bytes()).hexdigest(), digest)

    def test_wrong_inputs_leave_no_stage(self):
        for name, original, replacement in (
            ("icon.png", b"IEND", b"XEND"),
            ("LICENSE", b"LLCoolDave", b"unknown"),
            ("import.json", b"straight", b"premultiplied"),
        ):
            with self.subTest(name=name):
                path = self.source / name
                data = path.read_bytes()
                path.write_bytes(data.replace(original, replacement))
                with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
                    pickup_icon.stage(self.source, self.output)
                self.assertFalse(self.output.exists())
                path.write_bytes(data)

    def test_missing_notice_stops_import(self):
        (self.source / "LICENSE").unlink()
        with self.assertRaises(FileNotFoundError):
            pickup_icon.stage(self.source, self.output)
        self.assertFalse(self.output.exists())

    def test_stale_stage_is_never_repaired_in_place(self):
        pickup_icon.stage(self.source, self.output)
        extra = self.output / "unexpected"
        extra.touch()
        with self.assertRaisesRegex(ValueError, "expected exactly"):
            pickup_icon.stage(self.source, self.output)
        extra.unlink()

        path = self.output / "T_Archipelago.bgra"
        pixels = bytearray(path.read_bytes())
        pixels[3] ^= 1
        path.write_bytes(pixels)
        with self.assertRaisesRegex(ValueError, "invalid staged file"):
            pickup_icon.stage(self.source, self.output)
        self.assertEqual(path.read_bytes(), pixels)


if __name__ == "__main__":
    unittest.main()
