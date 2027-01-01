"""Tests for the focused Underground trial's room check, oracle, sheet and scripted route."""

import collections
import contextlib
import copy
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

import underground_trial as trial_tool

_ROOT = Path(__file__).resolve().parents[1]
# Seed 140114's placements, (item, receiving slot), from its spoiler (seed name
# 33583080539547898152, sha256 145a117a...), the rehearsal's first full match; cross-checked against
# w40-rehearsal's loopback oracle. Flags play no part in the trial.
_VEIN = {
    611000: (610022, 1), 611001: (610009, 1), 611002: (610013, 1), 611003: (610016, 2),
    611005: (610013, 2), 611006: (610000, 1), 611007: (610000, 1), 611008: (610007, 2),
    611009: (610008, 2), 611010: (610020, 1), 611011: (610015, 2), 611012: (610005, 2),
    611013: (610000, 1), 611014: (610014, 2), 611015: (610020, 2), 611016: (610017, 1),
    611017: (610012, 2), 611018: (610018, 2), 611019: (610006, 1), 611020: (610000, 1),
    611021: (610002, 1), 611022: (610008, 2), 611023: (610008, 2), 611024: (610017, 1),
    611025: (610024, 2), 611026: (610009, 2), 611027: (610008, 1), 611028: (610017, 2),
    611029: (610000, 2), 611030: (610023, 2), 611031: (610001, 2), 611032: (610010, 2),
    611033: (610014, 1),
}  # fmt: skip
_SCRIPT = {
    611000: (610016, 1), 611001: (610001, 1), 611002: (610022, 2), 611003: (610021, 1),
    611005: (610000, 2), 611006: (610008, 1), 611007: (610021, 2), 611008: (610024, 1),
    611009: (610000, 2), 611010: (610006, 1), 611011: (610011, 1), 611012: (610005, 1),
    611013: (610007, 2), 611014: (610019, 1), 611015: (610018, 1), 611016: (610012, 1),
    611017: (610015, 1), 611018: (610010, 1), 611019: (610007, 1), 611020: (610008, 1),
    611021: (610007, 1), 611022: (610000, 2), 611023: (610017, 2), 611024: (610023, 1),
    611025: (610007, 1), 611026: (610011, 2), 611027: (610002, 2), 611028: (610000, 1),
    611029: (610006, 2), 611030: (610007, 2), 611031: (610006, 2), 611032: (610019, 2),
    611033: (610000, 2),
}  # fmt: skip
_PLACEMENTS = {
    1: {loc: (item, to, 0) for loc, (item, to) in _VEIN.items()},
    2: {loc: (item, to, 0) for loc, (item, to) in _SCRIPT.items()},
}
_NAMES = {1: "Vein", 2: "Script"}
# The generated room's slot data for both slots (the real room's, as read_room returns it).
_DATA = {
    "slot_data_version": 1,
    "data_version": 3,
    "goal": "oliver",
    "features": {"extra_pickups": False, "oliver_seal": False},
    "partner": "none",
}
_SLOT_DATA = {1: _DATA, 2: _DATA}
# The steps and ledgers the spoiler gives, as w40-rehearsal's loopback oracle recorded them.
_OUTBOUND = [
    (611008, 610007),  # C: Loss Shard (S)
    (611018, 610018),  # C5: Loss Shard (L)
    (611023, 610008),  # R3: Queen Iron
    (611026, 610009),  # UC5: Local Pennant
    (611028, 610017),  # UC7: Vivifier, its own vanilla item
    (611030, 610023),  # Blue Hounds' chest: Queenslayer Blade
]
_DELIVERIES = [("bundle", 611012, 610005), ("map", 611014, 610019), ("veil", 611003, 610021)]
_SIX = [611008, 611018, 611023, 611026, 611028, 611030]
_SCRIPT_RECEIPTS = [
    (610007, 611008, 1),
    (610018, 611018, 1),
    (610008, 611023, 1),
    (610009, 611026, 1),
    (610017, 611028, 1),
    (610023, 611030, 1),
]
_CHECKPOINT = {"Vein": (_SIX, []), "Script": ([], _SCRIPT_RECEIPTS)}
_FINAL = {
    "Vein": (_SIX, [(610005, 611012, 2), (610019, 611014, 2), (610021, 611003, 2)]),
    "Script": ([611003, 611012, 611014], _SCRIPT_RECEIPTS),
}
_HEAVY_AXE = 610001


def _catalog(*options):
    """The world table tools/shared_data.py projects from data/ (what the package holds)."""
    with tempfile.TemporaryDirectory() as out:
        subprocess.run(
            [sys.executable, str(_ROOT / "tools/shared_data.py"), "--output", out, *options],
            check=True,
        )
        return json.loads((Path(out) / "world.json").read_text(encoding="utf-8"))


class TrialTest(unittest.TestCase):
    """Seed 140114 against the actual catalog, and the rooms the trial must refuse."""

    @classmethod
    def setUpClass(cls):
        cls.catalog = _catalog()

    def plan(self, placements=None, slot_data=None, catalog=None):
        return trial_tool.trial(
            catalog or self.catalog,
            _NAMES,
            placements or _PLACEMENTS,
            slot_data or _SLOT_DATA,
        )

    def refused(self, message, **room):
        with self.assertRaisesRegex(ValueError, message):
            self.plan(**room)

    def test_seed_140114_is_the_oracle(self):
        plan = self.plan()
        self.assertEqual(plan["outbound"], _OUTBOUND)
        self.assertEqual(plan["deliveries"], _DELIVERIES)
        self.assertEqual(trial_tool.checkpoint_ledgers(plan), _CHECKPOINT)
        self.assertEqual(trial_tool.final_ledgers(plan), _FINAL)

    def test_no_heavy_axe_in_the_focused_receipts(self):
        # Script's 611001 holds Vein's Heavy Axe; the focused route never checks it.
        for _, receipts in trial_tool.final_ledgers(self.plan()).values():
            self.assertNotIn(_HEAVY_AXE, [item for item, _, _ in receipts])

    def test_queenslayer_thorns_chest_only_where_blue_hounds_is_local(self):
        placements = copy.deepcopy(_PLACEMENTS)
        placements[1][611030] = (610023, 1, 0)
        self.assertEqual(self.plan(placements)["outbound"][-1], (611029, 610000))
        placements[1][611029] = (610000, 1, 0)
        self.refused("Neither veil chest", placements=placements)

    def test_a_ground_target_holding_a_vein_item_is_refused(self):
        for location in trial_tool.GROUND_TARGETS:
            placements = copy.deepcopy(_PLACEMENTS)
            item, _, flags = placements[1][location]
            placements[1][location] = (item, 1, flags)
            self.refused(f"targets \\[{location}\\] hold items for Vein", placements=placements)

    def test_vein_owning_its_map_in_its_own_world_is_refused(self):
        placements = copy.deepcopy(_PLACEMENTS)
        placements[1][611005] = (610019, 1, 0)
        self.refused("mask a UC5 leak", placements=placements)

    def test_each_incoming_type_takes_scripts_lowest_location(self):
        placements = copy.deepcopy(_PLACEMENTS)
        placements[2][611012] = (610005, 2, 0)  # the next bundle is Venom Cartridge x3 at 611017
        self.assertEqual(self.plan(placements)["deliveries"][0], ("bundle", 611017, 610015))

    def test_a_missing_incoming_type_is_refused(self):
        cases = {
            "bundle": (611012, 611017, 611018),
            "map": (611014,),
            "veil": (611003,),
        }
        for kind, locations in cases.items():
            placements = copy.deepcopy(_PLACEMENTS)
            for location in locations:
                item, _, flags = placements[2][location]
                placements[2][location] = (item, 2, flags)
            self.refused(f"Script holds no {kind} for Vein", placements=placements)

    def test_the_coin_or_seal_on_is_refused(self):
        for feature in ("extra_pickups", "oliver_seal"):
            data = {**_DATA, "features": {**_DATA["features"], feature: True}}
            self.refused("Vein has slot data", slot_data={1: data, 2: _DATA})
        placements = copy.deepcopy(_PLACEMENTS)
        placements[1][611004] = (610003, 1, 0)
        self.refused("not the 33", placements=placements)

    def test_a_data_version_2_package_is_refused(self):
        self.refused("data version 3", catalog=_catalog("--preview"))


class SheetTest(unittest.TestCase):
    """The game sheet keeps the loopback apart from what only the game can show."""

    @classmethod
    def setUpClass(cls):
        cls.catalog = _catalog()
        plan = trial_tool.trial(cls.catalog, _NAMES, _PLACEMENTS, _SLOT_DATA)
        cls.lines = trial_tool.sheet(cls.catalog, plan)

    def step(self, number):
        start = next(i for i, line in enumerate(self.lines) if line.startswith(f"Step {number}:"))
        end = next(
            (i for i in range(start + 1, len(self.lines)) if not self.lines[i].startswith("  ")),
            len(self.lines),
        )
        return "\n".join(self.lines[start:end])

    def test_names_the_chest_and_calls_the_evidence_future(self):
        self.assertEqual(self.lines[0], "Veil chest: 611030 RCU: Blue Hounds - shortcut chest")
        self.assertIn("the loopback does not prove it", self.lines[1])
        self.assertIn("Map: Den of the Dead absent", self.lines[2])
        self.assertIn("every item Vein gains comes from its receipts 0-2", self.lines[3])

    def test_each_ground_step_needs_its_attributable_event(self):
        for number, actor in enumerate(("C", "C5", "R3", "UC5", "UC7"), 1):
            step = self.step(number)
            self.assertIn(f"withheld the game's award of FieldTrigger_Item_{actor} at tick N", step)
            self.assertIn(
                f"event for FieldTrigger_Item_{actor}: gained=0, held=1, persistent=1", step
            )
            self.assertIn("'a removed trigger' does not identify the actor", step)

    def test_uc5_keeps_the_map_absent_and_uc7_gains_no_vivifier(self):
        self.assertIn(
            "Map: Den of the Dead still absent after the pickup, until Vein receipt 1", self.step(4)
        )
        self.assertIn("Script's item is the vanilla Vivifier: Vein gains none", self.step(5))
        self.assertNotIn("Vein gains none", self.step(1))

    def test_the_chest_needs_its_withheld_award_and_persistent_hold(self):
        step = self.step(6)
        self.assertIn("chests: withheld the game's award of BP_ItemBox4_2171", step)
        self.assertIn("persistent hold", step)
        self.assertIn("DA_JinkakuArticle_Drape2 count unchanged", step)


class _Room:
    """A loopback server in memory: checks push receipts as MultiServer.py does."""

    def __init__(self, placements, tamper=None):
        self.placements = placements
        self.checked = {1: [], 2: []}
        self.received = {1: [], 2: []}
        self.clients = collections.defaultdict(list)
        self.tamper = tamper or (lambda finder, location, receipt: [(None, receipt)])
        self.after_sync = {}  # slot: receipt the room adds once a tracker read that slot

    @contextlib.contextmanager
    def connect(self, port, name, tags=("AP",)):
        del port
        slot = next(number for number, other in _NAMES.items() if other == name)
        client = _Client(self, slot)
        self.clients[slot].append(client)
        try:
            yield client, {"slot": slot, "checked_locations": list(self.checked[slot])}
        finally:
            self.clients[slot].remove(client)
            if "Tracker" in tags and slot in self.after_sync:
                late = self.after_sync.pop(slot)
                self.received[slot].append(late)
                for other in self.clients[slot]:
                    other.packets.append({"index": len(self.received[slot]) - 1, "items": [late]})

    def check(self, client, connected, location):
        del connected
        finder = client.slot
        self.checked[finder].append(location)
        item, receiver, _ = self.placements[finder][location]
        for to, receipt in self.tamper(finder, location, (item, location, finder)):
            to = receiver if to is None else to
            self.received[to].append(receipt)
            for other in self.clients[to]:
                other.packets.append({"index": len(self.received[to]) - 1, "items": [receipt]})


class _Client:
    """One connection to the in-memory room: Sync answers and pushed receipts, in order."""

    def __init__(self, room, slot):
        self.room = room
        self.slot = slot
        self.packets = collections.deque()

    def send(self, cmd):
        assert cmd == "Sync"
        if self.room.received[self.slot]:
            self.packets.append({"index": 0, "items": list(self.room.received[self.slot])})

    def receive(self, cmd, timeout=None):
        del timeout
        assert cmd == "ReceivedItems"
        if not self.packets:
            raise TimeoutError(cmd)
        packet = self.packets.popleft()
        items = [{"item": i, "location": loc, "player": p} for i, loc, p in packet["items"]]
        return {"index": packet["index"], "items": items}


class RouteTest(unittest.TestCase):
    """The scripted order against the oracle, and the servers that must fail it."""

    @classmethod
    def setUpClass(cls):
        catalog = _catalog()
        cls.plan = trial_tool.trial(catalog, _NAMES, _PLACEMENTS, _SLOT_DATA)

    def play(self, room):
        with (
            mock.patch.object(trial_tool.ap_test_rig, "connect_player", room.connect),
            mock.patch.object(trial_tool.ap_test_rig, "check", room.check),
            mock.patch("builtins.print"),
        ):
            trial_tool.play(0, self.plan)

    def test_the_honest_room_matches_the_oracle_in_order(self):
        room = _Room(_PLACEMENTS)
        self.play(room)
        self.assertEqual(room.checked, {1: _SIX, 2: [611012, 611014, 611003]})
        self.assertEqual(room.received, {1: _FINAL["Vein"][1], 2: _SCRIPT_RECEIPTS})

    def test_a_vein_receipt_during_the_outbound_checks_fails(self):
        def echo(finder, location, receipt):
            del finder
            extra = [(1, (_HEAVY_AXE, 611001, 2))] if location == 611023 else []
            return [(None, receipt), *extra]

        with self.assertRaisesRegex(RuntimeError, "Vein received"):
            self.play(_Room(_PLACEMENTS, echo))

    def test_a_vein_receipt_after_the_checkpoint_sync_fails(self):
        room = _Room(_PLACEMENTS)
        room.after_sync[1] = (_HEAVY_AXE, 611001, 2)  # after the checkpoint, before any delivery
        with self.assertRaisesRegex(RuntimeError, "Vein expected"):
            self.play(room)
        self.assertEqual(room.checked[2], [611012])

    def test_a_misindexed_or_extra_script_receipt_fails(self):
        def double(finder, location, receipt):
            del finder
            return [(None, receipt)] * (2 if location == 611008 else 1)

        with self.assertRaisesRegex(RuntimeError, "Script"):
            self.play(_Room(_PLACEMENTS, double))

    def test_a_wrong_delivery_fails(self):
        def swap(finder, location, receipt):
            return [(None, (_HEAVY_AXE, location, finder) if location == 611014 else receipt)]

        with self.assertRaisesRegex(RuntimeError, "Vein expected"):
            self.play(_Room(_PLACEMENTS, swap))


if __name__ == "__main__":
    unittest.main()
