"""Tests for the generated room's player files and scenario reading."""

from pathlib import Path
import unittest

from ap_generated_room import fits
from ap_generated_room import player_yaml
from ap_generated_room import scenario

_NAMES = {1: "Vein", 2: "Script"}
# Room A's placements as its spoiler lists them (seed 79012): (item, receiving slot, flags).
_ROOM_A = {
    1: {
        611000: (610002, 2, 2),  # Add4 pickup: Juggernaut Sledgehammer (Script)
        611001: (610000, 2, 0),  # UC4 pickup: Awake MJ018 (Script)
        611002: (610002, 1, 2),  # first chest: Juggernaut Sledgehammer (Vein)
        611003: (610000, 2, 0),  # Oliver Collins: Awake MJ018 (Script)
    },
    2: {
        611000: (610001, 1, 0),  # Heavy Axe (Vein)
        611001: (610001, 2, 0),  # Heavy Axe (Script)
        611002: (610000, 1, 0),  # Awake MJ018 (Vein)
        611003: (610000, 1, 0),  # Awake MJ018 (Vein)
    },
}


class PlayerYamlTest(unittest.TestCase):
    """The player files follow the apworld's template."""

    def test_matches_the_apworld_template(self):
        template = Path(__file__).resolve().parents[1] / "apworld" / "CodeVein.yaml"
        lines = [
            line
            for line in template.read_text(encoding="utf-8").splitlines()
            if not line.lstrip().startswith("#")
        ]
        self.assertEqual(player_yaml("CodeVein", False), "\n".join(lines) + "\n")

    def test_sets_extra_pickups(self):
        self.assertIn("  extra_pickups: true\n", player_yaml("Vein", True))


class ScenarioTest(unittest.TestCase):
    """What a room offers #79, read from its placements."""

    def test_room_a(self):
        summary = scenario(_NAMES, _ROOM_A)
        self.assertEqual(summary["add4"], (610002, "Script"))
        self.assertEqual(summary["remote"], {610001: [611000], 610000: [611002, 611003]})
        self.assertEqual(summary["collectable"], [611001, 611003])
        self.assertEqual(summary["active"], [611000, 611001, 611002, 611003])
        self.assertTrue(fits(summary))

    def test_a_room_without_a_repeated_receipt_does_not_fit(self):
        placements = {1: dict(_ROOM_A[1]), 2: dict(_ROOM_A[2])}
        placements[2][611003] = (610003, 1, 0)
        self.assertFalse(fits(scenario(_NAMES, placements)))

    def test_add4_kept_in_veins_world_does_not_fit(self):
        placements = {1: dict(_ROOM_A[1]), 2: dict(_ROOM_A[2])}
        placements[1][611000] = (610002, 1, 2)
        summary = scenario(_NAMES, placements)
        self.assertEqual(summary["add4"], (610002, "Vein"))
        self.assertFalse(fits(summary))

    def test_nothing_to_collect_does_not_fit(self):
        placements = {1: dict(_ROOM_A[1]), 2: dict(_ROOM_A[2])}
        placements[1][611001] = (610000, 1, 0)
        placements[1][611003] = (610000, 1, 0)
        summary = scenario(_NAMES, placements)
        self.assertEqual(summary["collectable"], [])
        self.assertFalse(fits(summary))


if __name__ == "__main__":
    unittest.main()
