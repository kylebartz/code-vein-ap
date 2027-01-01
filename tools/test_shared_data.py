"""Exercise the shared-data CLI with the reviewed Underground data."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import zipfile

_ROOT = Path(__file__).resolve().parents[1]


class PreviewTest(unittest.TestCase):
    """Check validation failures and the five-check preview fixture's three interfaces."""

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.work = Path(directory.name)
        self.data = self.work / "data"
        self.data.mkdir()
        self.catalog = json.loads((_ROOT / "data/catalog.json").read_text(encoding="utf-8"))

    def generate(self, name="out"):
        (self.data / "catalog.json").write_text(json.dumps(self.catalog), encoding="utf-8")
        return subprocess.run(
            [
                sys.executable,
                "-E",
                "-s",
                str(_ROOT / "tools/shared_data.py"),
                "--data",
                str(self.data),
                "--preview",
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

    def test_duplicate_key_is_rejected(self):
        first, second, *_ = self.catalog["items"]
        second["key"] = first["key"]
        self.rejects("duplicate key")

    def test_location_in_item_range_is_rejected(self):
        self.catalog["locations"][0]["id"] = 610999
        self.rejects("locations ID range")

    def test_fixture_id_is_rejected(self):
        self.catalog["items"][0]["id"] = 590001
        self.rejects("items ID range")

    def test_dangling_vanilla_item_is_rejected(self):
        self.catalog["locations"][0]["vanilla_item"] = 610999
        self.rejects("unknown item")

    def test_dangling_rule_item_is_rejected(self):
        self.catalog["locations"][0]["requires"] = {"610999": 1}
        self.rejects("unknown requirement item")

    def test_item_key_that_names_a_feature_is_rejected(self):
        self.catalog["items"][0]["key"] = "oliver_seal"
        self.rejects("item key is a feature")

    def test_seal_with_article_is_rejected(self):
        seal = next(row for row in self.catalog["items"] if row["kind"] == "seal")
        seal["article"] = self.catalog["items"][0]["article"] + "_2"
        self.rejects("a seal is unique state")

    def test_article_item_without_article_is_rejected(self):
        self.catalog["items"][0]["article"] = None
        self.rejects("invalid article path")

    def test_feature_item_as_vanilla_reward_is_rejected(self):
        seal = next(row for row in self.catalog["items"] if row["kind"] == "seal")
        self.catalog["locations"][0]["vanilla_item"] = seal["id"]
        self.rejects("invalid feature")

    def test_item_with_unknown_feature_is_rejected(self):
        self.catalog["items"][0]["feature"] = "missing"
        self.rejects("invalid feature")

    def test_schema_1_catalog_is_rejected(self):
        self.catalog["schema_version"] = 1
        self.rejects("unsupported schema_version")

    def test_same_article_has_two_checks_in_both_json_outputs(self):
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        output = self.work / "out"
        world = json.loads((output / "world.json").read_text(encoding="utf-8"))
        tracker = json.loads((output / "tracker.json").read_text(encoding="utf-8"))
        # Preview IDs from data/catalog.json; placement keys from research/checks-rcu.md.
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

    def test_preview_options_control_coin_check_and_oliver_seal(self):
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        for filename in ("world.json", "tracker.json"):
            with self.subTest(filename=filename):
                data = json.loads((self.work / "out" / filename).read_text(encoding="utf-8"))
                # Both off by default: the Seal waits for #121's gate (data/README.md).
                self.assertEqual(data["features"], {"extra_pickups": False, "oliver_seal": False})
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
                for key, row in locations.items():
                    self.assertEqual(row["requires"], {"610004": 1} if key == "oliver" else {})
                seal = next(row for row in data["items"] if row["id"] == 610004)
                self.assertEqual(
                    (seal["key"], seal["kind"], seal["feature"], seal["unique"]),
                    ("seal_oliver_collins", "seal", "oliver_seal", True),
                )
                for row in data["items"]:
                    if row["id"] != 610004:
                        self.assertIsNone(row["feature"])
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

    def test_preview_header_is_a_separate_namespace(self):
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        output = self.work / "out"
        # data/README.md: the fixture never replaces the client's cvap::shared_data.
        self.assertEqual(
            sorted(path.name for path in output.iterdir()),
            ["preview_data.h", "tracker.json", "world.json"],
        )
        header = (output / "preview_data.h").read_text(encoding="utf-8")
        self.assertIn("#ifndef PREVIEW_DATA_H_", header)
        self.assertIn("namespace cvap::preview_data {", header)
        self.assertIn("kDataVersion = 2;", header)


class UndergroundTest(unittest.TestCase):
    """The default 34-check projection against the independent Steam #9 journal."""

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.work = Path(directory.name)
        self.source = self.work / "data"
        self.source.mkdir()
        self.preview = json.loads((_ROOT / "data/catalog.json").read_text(encoding="utf-8"))
        self.extension = json.loads((_ROOT / "data/underground.json").read_text(encoding="utf-8"))

    def generate(self):
        for name, data in (("catalog", self.preview), ("underground", self.extension)):
            (self.source / f"{name}.json").write_text(json.dumps(data), encoding="utf-8")
        return subprocess.run(
            [
                sys.executable,
                "-E",
                "-s",
                str(_ROOT / "tools/shared_data.py"),
                "--data",
                str(self.source),
                "--output",
                str(self.work / "out"),
            ],
            check=False,
            capture_output=True,
            text=True,
        )

    def read(self, filename):
        return json.loads((self.work / "out" / filename).read_text(encoding="utf-8"))

    def rejects(self, diagnostic):
        result = self.generate()
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn(diagnostic, result.stderr)
        self.assertFalse((self.work / "out").exists())

    def test_previous_revision_and_group_names_are_required(self):
        self.extension["base_data_version"] = 1
        self.rejects("base version")
        self.extension["base_data_version"] = 2
        self.extension["data_version"] = 2
        self.rejects("increase")
        self.extension["data_version"] = 3
        self.extension["groups"]["weapons"] = "Different"
        self.rejects("duplicate group")

    def test_extra_group_cannot_replace_a_preview_display_name(self):
        self.extension["groups"]["veils"] = "Upgrade Materials"
        self.rejects("duplicate group name")

    def test_preview_actor_cannot_be_reused(self):
        self.extension["locations"][0]["game_key"] = "St02_Underpass_GameBP.BP_ItemBox2_1139"
        self.rejects("duplicate game_key")

    def test_one_receipt_must_give_the_whole_bundle(self):
        self.extension["items"][0]["count"] = 1  # Regen Inducer x5
        self.rejects("count does not match")

    def test_all_placements_match_journal_and_header(self):
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        world = self.read("world.json")
        self.assertEqual(world["data_version"], 3)
        self.assertEqual(world["goal_location"], 611003)
        for section in ("locations", "items"):
            self.assertEqual(world[section][:5], self.preview[section])

        placements = {row["game_key"]: row for row in world["locations"]}
        self.assertEqual(len(placements), 34)
        self.assertEqual(placements.pop("Boss_St02")["vanilla_item"], 610002)
        items = {row["id"]: row for row in world["items"]}
        header = (self.work / "out/shared_data.h").read_text(encoding="utf-8")
        journal = (_ROOT / "research/checks-rcu.md").read_text(encoding="utf-8")
        for line in journal.splitlines():
            if not line.startswith("| `") or " | Fresh " not in line:
                continue
            actor, kind, reward, article, _, _ = line.strip("| ").split(" | ")
            actor = actor.strip("`")
            level = "St02_St05" if actor == "FieldTrigger_Item_UC5" else "St02_Underpass"
            game_key = f"{level}_GameBP.{actor}"
            row = placements.pop(game_key)
            item = items[row["vanilla_item"]]
            name, count = reward.rsplit(" ×", 1)
            self.assertEqual(row["kind"], kind)
            self.assertEqual(item["name"], name if count == "1" else f"{name} x{count}")
            self.assertEqual(item["count"], int(count))
            self.assertEqual(item["article"].split("/")[-1].lower(), article.strip("`").lower())
            self.assertIn(f'Location{{{row["id"]}, "{game_key}"', header)
            self.assertIn(f'"{item["article"]}"', header)
        self.assertFalse(placements)

    def test_header_is_the_clients_namespace(self):
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        output = self.work / "out"
        self.assertEqual(
            sorted(path.name for path in output.iterdir()),
            ["shared_data.h", "tracker.json", "world.json"],
        )
        header = (output / "shared_data.h").read_text(encoding="utf-8")
        self.assertIn("#ifndef SHARED_DATA_H_", header)
        self.assertIn("namespace cvap::shared_data {", header)
        self.assertIn("kDataVersion = 3;", header)
        self.assertNotIn("preview", header.lower())

    def test_regeneration_drops_the_preview_header_it_wrote(self):
        output = self.work / "out"
        output.mkdir()
        stale = """// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Generated by tools/shared_data.py.
// The five-check preview fixture (data/README.md): never in place of cvap::shared_data.
#ifndef PREVIEW_DATA_H_
#define PREVIEW_DATA_H_

namespace cvap::preview_data {}
#endif  // PREVIEW_DATA_H_
"""
        (output / "preview_data.h").write_text(stale, encoding="utf-8")
        (output / "checks.zip").write_bytes(b"kept")
        (output / "notes.h").write_text("namespace cvap::preview_data {}\n", encoding="utf-8")
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(
            sorted(path.name for path in output.iterdir()),
            ["checks.zip", "notes.h", "shared_data.h", "tracker.json", "world.json"],
        )

    def test_regeneration_keeps_a_header_it_did_not_write(self):
        output = self.work / "out"
        output.mkdir()
        (output / "preview_data.h").write_text("// hand-written\n", encoding="utf-8")
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(
            (output / "preview_data.h").read_text(encoding="utf-8"), "// hand-written\n"
        )

    def test_quoted_generator_marker_does_not_identify_a_generated_header(self):
        output = self.work / "out"
        output.mkdir()
        header = output / "preview_data.h"
        for prefix in (
            "// Hand-written",
            "// Copyright 2026 Kyle Bartz\n// SPDX-License-Identifier: MIT\n",
        ):
            with self.subTest(prefix=prefix):
                text = (
                    f"{prefix}\n// Generated by tools/shared_data.py.\n#ifndef LOCAL_H_\n#endif\n"
                )
                header.write_text(text, encoding="utf-8")
                result = self.generate()
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(header.read_text(encoding="utf-8"), text)

    def test_projection_counts_and_exit_rules(self):
        result = self.generate()
        self.assertEqual(result.returncode, 0, result.stderr)
        world = self.read("world.json")
        tracker = self.read("tracker.json")
        self.assertEqual(tracker["data_version"], 3)
        self.assertTrue(all("vanilla_item" not in row for row in tracker["locations"]))
        self.assertEqual(
            world["location_groups"]["Ruined City Underground"], list(range(611000, 611034))
        )
        self.assertEqual(world["location_groups"]["Boss Rewards"], [611003])
        self.assertEqual(
            {r["id"] for r in world["locations"] if r["vanilla_item"] == 610000},
            {611000, 611001, 611005, 611006, 611007},
        )
        for data in (world, tracker):
            rows = data["locations"]
            self.assertEqual([r["id"] for r in rows if r["feature"]], [611004])
            self.assertEqual([r["id"] for r in rows if r["kind"] == "boss"], [611003])
            self.assertEqual(sum(r["kind"] == "ground" for r in rows), 27)
            self.assertEqual(sum(r["kind"] == "chest" for r in rows), 6)
            self.assertEqual(
                {r["id"]: r["requires"] for r in rows if r["requires"]},
                {611003: {"610004": 1}, 611026: {"610004": 1}, 611028: {"610004": 1}},
            )

    def test_archive_carries_the_preview_world_only_when_requested(self):
        for flags, version, count in (([], 3, 34), (["--preview"], 2, 5)):
            with self.subTest(flags=flags):
                target = self.work / f"sample{version}.apworld"
                subprocess.run(
                    [
                        sys.executable,
                        "-E",
                        "-s",
                        str(_ROOT / "apworld/package.py"),
                        "--output",
                        str(target),
                        *flags,
                    ],
                    check=True,
                    capture_output=True,
                )
                with zipfile.ZipFile(target) as archive:
                    world = json.loads(archive.read("codevein/world.json"))
                self.assertEqual(world["data_version"], version)
                self.assertEqual(len(world["locations"]), count)
