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


class PackTest(unittest.TestCase):
    """Load the published pack entry points from a fresh extraction."""

    def test_zip(self):
        with tempfile.TemporaryDirectory() as directory:
            scratch = Path(directory)
            archive = scratch / "pack.zip"
            subprocess.run(
                [sys.executable, str(PACK / "package.py"), "--output", str(archive)], check=True
            )
            with zipfile.ZipFile(archive) as packed:
                self.assertIsNone(packed.testzip())
                manifest = json.loads(packed.read("manifest.json"))
                self.assertEqual(manifest["game_name"], "Code Vein")
                self.assertEqual(set(manifest["variants"]), {"map", "items"})
                tracker = json.loads(packed.read("tracker.json"))
                self.assertEqual(
                    {row["id"] for row in tracker["items"]}, set(range(610000, 610004))
                )
                self.assertEqual(
                    {row["id"] for row in tracker["locations"]}, set(range(611000, 611005))
                )
                self.assertTrue(all("vanilla_item" not in row for row in tracker["locations"]))
                locations = json.loads(packed.read("data/locations.json"))
                packed.extractall(scratch)
            bindings = []
            for location in locations:
                (section,) = location["sections"]
                (visibility,) = location["visibility_rules"]
                (access,) = section["access_rules"]
                bindings.append(
                    "\t".join(
                        (
                            location["short_name"],
                            f"{location['name']}/{section['name']}",
                            section["hosted_item"],
                            visibility,
                            access,
                        )
                    )
                )
            (scratch / "test-bindings.tsv").write_text("\n".join(bindings) + "\n", encoding="utf-8")
            lua = os.environ.get("LUA", "lua")
            self.assertIsNotNone(shutil.which(lua), "Install Lua or set LUA to its executable")
            for variant in ("map", "items"):
                for scenario in ([], ["gated"], ["unknown"]):
                    with self.subTest(variant=variant, scenario=scenario):
                        subprocess.run(
                            [lua, str(PACK / "tests/callbacks.lua"), directory, variant, *scenario],
                            check=True,
                        )


if __name__ == "__main__":
    unittest.main()
