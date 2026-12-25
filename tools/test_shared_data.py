"""Exercise the shared-data CLI with the reviewed Underground data."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

_ROOT = Path(__file__).resolve().parents[1]


class SharedDataTest(unittest.TestCase):
    """Check validation failures and the three generated interfaces."""

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.work = Path(directory.name)
        self.data = self.work / "data"
        self.data.mkdir()
        self.catalog = json.loads((_ROOT / "data/catalog.json").read_text(encoding="utf-8"))
        self.ledger = json.loads((_ROOT / "data/ids.json").read_text(encoding="utf-8"))

    def generate(self, name="out"):
        for filename, payload in (("catalog.json", self.catalog), ("ids.json", self.ledger)):
            (self.data / filename).write_text(json.dumps(payload), encoding="utf-8")
        return subprocess.run(
            [
                sys.executable,
                "-E",
                "-s",
                str(_ROOT / "tools/shared_data.py"),
                "--data",
                str(self.data),
                "--output",
                str(self.work / name),
            ],
            check=False,
            capture_output=True,
            text=True,
        )

    def rejects(self, diagnostic):
        result = self.generate()
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn(diagnostic, result.stderr)
        self.assertFalse((self.work / "out").exists())

    def test_duplicate_game_key_is_rejected(self):
        first, second, *_ = self.catalog["locations"]
        second["game_key"] = first["game_key"]
        self.rejects("duplicate game_key")

    def test_duplicate_id_is_rejected(self):
        first, second, *_ = self.catalog["locations"]
        second["id"] = first["id"]
        self.rejects("duplicate id")

    def test_retired_id_is_rejected(self):
        self.ledger["locations"][0]["retired"] = True
        self.rejects("retired ID")

    def test_renumbering_or_reassigning_an_id_is_rejected(self):
        self.catalog["locations"][0]["key"] = "another_pickup"
        self.rejects("registered identity")

    def test_fixture_id_is_rejected(self):
        self.catalog["items"][0]["id"] = 590001
        self.rejects("items ID range")

    def test_dangling_vanilla_item_is_rejected(self):
        self.catalog["locations"][0]["vanilla_item"] = 610999
        self.rejects("unknown item")

    def test_dangling_rule_item_is_rejected(self):
        self.catalog["locations"][0]["requires"] = {"610999": 1}
        self.rejects("unknown requirement item")

    def test_same_article_has_two_checks_in_both_json_outputs(self):
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        output = self.work / "out"
        world = json.loads((output / "world.json").read_text(encoding="utf-8"))
        tracker = json.loads((output / "tracker.json").read_text(encoding="utf-8"))
        # Stable IDs from the reviewed ledger; placement keys from research/checks-rcu.md.
        awake = next(item for item in world["items"] if item["name"] == "Awake MJ018")
        self.assertEqual(awake["id"], 610000)
        expected = (
            (611000, "awake_add4", "St02_Underpass_GameBP.BP_FieldTriggerItem_Add4"),
            (611001, "awake_uc4", "St02_Underpass_GameBP.FieldTrigger_Item_UC4"),
        )
        for code, key, game_key in expected:
            with self.subTest(key=key):
                check = next(row for row in world["locations"] if row["id"] == code)
                self.assertEqual(check["key"], key)
                self.assertEqual(check["game_key"], game_key)
                self.assertEqual(check["vanilla_item"], 610000)
                self.assertEqual(check["vanilla_count"], 1)
                mapping = next(row for row in tracker["locations"] if row["id"] == code)
                self.assertEqual(mapping["key"], key)
        self.assertNotIn("vanilla_item", tracker["locations"][0])

    def test_preview_option_only_controls_coin_check(self):
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        for filename in ("world.json", "tracker.json"):
            with self.subTest(filename=filename):
                data = json.loads((self.work / "out" / filename).read_text(encoding="utf-8"))
                self.assertEqual(data["features"], {"extra_pickups": False})
                locations = {row["key"]: row for row in data["locations"]}
                self.assertEqual(
                    set(locations),
                    {
                        "awake_add4",
                        "awake_uc4",
                        "first_chest",
                        "oliver",
                        "locker_coin",
                    },
                )
                self.assertEqual(locations["locker_coin"]["feature"], "extra_pickups")
                for key in ("awake_add4", "awake_uc4", "first_chest", "oliver"):
                    self.assertIsNone(locations[key]["feature"])
                for row in locations.values():
                    self.assertEqual(row["requires"], {})
                self.assertEqual(data["goal_location"], locations["oliver"]["id"])

    def test_world_uses_scope_names_and_location_groups(self):
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        world = json.loads((self.work / "out" / "world.json").read_text(encoding="utf-8"))
        self.assertEqual(
            world["location_groups"],
            {
                "Ruined City Underground": [611000, 611001, 611002, 611003, 611004],
                "Boss Rewards": [611003],
            },
        )
        names = {row["id"]: row["name"] for row in world["locations"]}
        self.assertEqual(names[611002], "RCU: Heavy Axe - first chest")
        self.assertEqual(names[611003], "RCU: Juggernaut Sledgehammer - Oliver Collins")

    def test_generation_is_independent_of_table_order(self):
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        for section in ("locations", "items", "regions"):
            self.catalog[section].reverse()
        result = self.generate("reordered")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(
            {path.name: path.read_bytes() for path in (self.work / "out").iterdir()},
            {path.name: path.read_bytes() for path in (self.work / "reordered").iterdir()},
        )
