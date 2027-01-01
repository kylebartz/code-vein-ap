"""Tests for the generated room's player files and scenario reading."""

from contextlib import contextmanager
import json
from pathlib import Path
import unittest
from unittest import mock

import ap_generated_room as rooms
from ap_generated_room import check_ledgers
from ap_generated_room import check_rewards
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


class RewardTest(unittest.TestCase):
    """#108's swaps and the ChecksFinder spoiler for seed 123002."""

    def test_serve_refuses_an_unexpected_room_before_launch(self):
        with (
            mock.patch.object(rooms, "read_catalog", return_value={"data_version": 2}),
            mock.patch.object(rooms, "_generate", return_value=Path("wrong.archipelago")) as made,
            mock.patch.object(
                rooms, "read_room", return_value=("wrong", _NAMES, _ROOM_A, {1: {}, 2: {}})
            ),
            mock.patch.object(rooms.ap_test_rig, "serve_room") as serve,
            mock.patch.object(rooms.tempfile, "mkdtemp", return_value="."),
            mock.patch("sys.stderr"),
            mock.patch("sys.argv", ["room", "serve", "--room", "swaps", "--apworld", "test"]),
        ):
            self.assertEqual(rooms.main(), 1)
            made.assert_called_once()
            serve.assert_not_called()

    def test_player_files(self):
        self.assertIn(
            "  local_items: [Heavy Axe, Juggernaut Sledgehammer, Awake MJ018]\n",
            player_yaml("Vein", False, "swaps"),
        )
        self.assertEqual(player_yaml("Vein", False, "foreign"), player_yaml("Vein", False))
        self.assertEqual(
            player_yaml("Script", False, "foreign"),
            "name: Script\ngame: ChecksFinder\nChecksFinder: {}\n",
        )

    def test_swaps(self):
        placements = {
            611000: (610001, 1, 2),
            611001: (610002, 1, 2),
            611002: (610000, 1, 0),
            611003: (610000, 1, 0),
        }
        check_rewards("swaps", _NAMES, {1: placements})
        for change in (
            {611000: placements[611001], 611001: placements[611000]},
            {611002: (610000, 2, 0)},
            {611003: (610002, 1, 2)},
            {611004: (610003, 1, 0)},
        ):
            with self.subTest(change=change), self.assertRaises(ValueError):
                check_rewards("swaps", _NAMES, {1: placements | change})

    def test_foreign(self):
        placements = {
            611000: (80002, 2, 1),
            611001: (80002, 2, 1),
            611002: (80001, 2, 1),
            611003: (80002, 2, 1),
        }
        check_rewards("foreign", _NAMES, {1: placements})
        with self.assertRaises(ValueError):
            check_rewards("foreign", _NAMES, {1: placements | {611002: (80001, 1, 1)}})
        with self.assertRaises(ValueError):
            check_rewards("foreign", {1: "Script", 2: "Vein"}, {1: placements})


# Seed 125004's spoiler as research/ap-test-rig.md#room lists it: (item, receiving slot, flags).
_SEAL = {
    1: {
        611000: (610000, 2, 0),  # Add4: Awake MJ018 (Script)
        611001: (610002, 2, 2),  # UC4: Juggernaut Sledgehammer (Script)
        611002: (610000, 1, 0),  # first chest: Awake MJ018 (Vein)
        611003: (610003, 1, 0),  # Oliver: Antique Coin (Vein)
        611004: (610002, 1, 2),  # Coin: Juggernaut Sledgehammer (Vein)
    },
    2: {
        611000: (610001, 2, 0),  # Heavy Axe (Script)
        611001: (610001, 1, 0),  # Heavy Axe (Vein)
        611002: (610004, 1, 1),  # Seal: Oliver Collins (Vein)
        611003: (610000, 2, 0),  # Awake MJ018 (Script)
    },
}
# The rehearsal's final server state, from the same section: checked locations and receipts
# (item, location, finding slot) by index.
_SEAL_LEDGERS = {
    "Vein": (
        [611000, 611001, 611002, 611003, 611004],
        [
            (610000, 611002, 1),
            (610002, 611004, 1),
            (610001, 611001, 2),
            (610004, 611002, 2),
            (610003, 611003, 1),
        ],
    ),
    "Script": ([611001, 611002], [(610000, 611000, 1), (610002, 611001, 1)]),
}


def _seal_room(player, reject_replay, start, early=None):
    """One server, with independent command replies for every slot, reconnect and tracker."""
    checked = {name: set() for name in _SEAL_LEDGERS}
    goals = set()
    listeners = []

    @contextmanager
    def connect(port, name, **_options):
        del port
        slot = 1 if name == "Vein" else 2
        inbox = []
        listeners.append(inbox)

        def broadcast():
            for packets in listeners:
                packets.append({"cmd": "PrintJSON", "type": "Goal", **player})

        def send(command, **args):
            if command == "LocationChecks":
                new = sorted(set(args["locations"]) - checked[name])
                checked[name].update(new)
                if early in new and name == "Vein":
                    broadcast()
                if new:
                    inbox.append({"cmd": "RoomUpdate", "checked_locations": new})
            elif command == "StatusUpdate":
                if name not in goals:
                    goals.add(name)
                    broadcast()
                elif reject_replay:
                    inbox.append({"cmd": "InvalidPacket"})
            elif command == "Sync":
                inbox.append(
                    {
                        "cmd": "ReceivedItems",
                        "index": start,
                        "items": [
                            {"item": item, "location": loc, "player": finder}
                            for item, loc, finder in _SEAL_LEDGERS[name][1]
                        ],
                    }
                )
            else:
                raise AssertionError(command)

        def receive(**_options):
            if not inbox:
                raise TimeoutError()
            frame = json.dumps(inbox)
            inbox.clear()
            return frame

        client = rooms.ap_test_rig.Client(mock.Mock(recv=receive))
        with mock.patch.object(client, "send", send):
            yield client, {"team": 0, "slot": slot, "checked_locations": sorted(checked[name])}
        listeners.pop()

    return connect


class SealTest(unittest.TestCase):
    """The #125 rehearsal room: Vein's Seal in Script's world."""

    def test_player_files(self):
        vein = player_yaml("Vein", True, "seal")
        self.assertIn("  extra_pickups: true\n", vein)
        self.assertIn("  oliver_seal: true\n", vein)
        self.assertIn("  partner: none\n", vein)
        self.assertEqual(player_yaml("Script", False, "seal"), player_yaml("Script", False))

    def test_default_room_is_unchanged(self):
        self.assertEqual(rooms.ROOMS["a"], (79012, False))
        self.assertIn("  oliver_seal: false\n", player_yaml("Vein", False))
        check_rewards("a", _NAMES, _ROOM_A)

    def test_placements(self):
        self.assertEqual(rooms.ROOMS["seal"], (125004, True))
        check_rewards("seal", _NAMES, _SEAL)
        for slot, location, placement in (
            (2, 611002, (610000, 2, 0)),  # the Seal kept in Script's world
            (2, 611001, (610001, 2, 0)),  # Script sends Vein nothing ordinary
            (1, 611004, (610003, 1, 0)),  # the Coin gives its own vanilla award
        ):
            changed = {number: dict(checks) for number, checks in _SEAL.items()}
            changed[slot][location] = placement
            with self.subTest(slot=slot, location=location), self.assertRaises(ValueError):
                check_rewards("seal", _NAMES, changed)

    def test_replay_requires_success_and_full_receipts(self):
        # MultiServer broadcasts Goal to all teams with the finishing player's identity.
        vein = {"team": 0, "slot": 1}
        for player, reject, start, error in (
            (vein, False, 0, None),
            (vein, True, 0, "InvalidPacket"),
            (vein, False, 7, "index"),
            ({"team": 0, "slot": 2}, False, 0, "one Goal"),
            ({"team": 1, "slot": 1}, False, 0, "one Goal"),
        ):
            with (
                self.subTest(player=player, reject=reject, start=start),
                mock.patch.object(
                    rooms.ap_test_rig, "connect_player", _seal_room(player, reject, start)
                ),
                mock.patch("sys.stdout"),
            ):
                if error is None:
                    rooms.rehearse_route(38281)
                else:
                    with self.assertRaisesRegex(RuntimeError, error):
                        rooms.rehearse_route(38281)

    def test_goal_before_the_check_acknowledgement(self):
        for early in (611002, 611000, 611003):
            server = _seal_room({"team": 0, "slot": 1}, False, 0, early)
            with (
                self.subTest(early=early),
                mock.patch.object(rooms.ap_test_rig, "connect_player", server),
                mock.patch("sys.stdout"),
                self.assertRaisesRegex(RuntimeError, "Goal"),
            ):
                rooms.rehearse_route(38281)

    def test_ledgers(self):
        check_ledgers(_SEAL_LEDGERS)
        for name, change in (
            ("Vein", ([611000, 611001, 611002, 611004], _SEAL_LEDGERS["Vein"][1])),
            ("Vein", (_SEAL_LEDGERS["Vein"][0], _SEAL_LEDGERS["Vein"][1] * 2)),
            ("Script", ([611001, 611002], [(610000, 611000, 1)])),
        ):
            with self.subTest(name=name, change=change), self.assertRaises(ValueError):
                check_ledgers(_SEAL_LEDGERS | {name: change})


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


# data/README.md, "Offline Underground catalog": 29 locations past the preview's five, the Coin
# optional, and the Seal gating Oliver and two exit-side pickups (research/checks-rcu.md).
_V3 = list(range(611000, 611034))
_V3_GATED = (611003, 611026, 611028)


def _v3_catalog(version=3, gated=_V3_GATED):
    return {
        "data_version": version,
        "locations": [
            {"id": loc, "requires": {"610004": 1} if loc in gated else {}} for loc in _V3
        ],
    }


def _v3_room(extra_pickups, oliver_seal):
    """Every check of both slots gives the other slot Awake, and each Seal sits at 611033.

    The Seals come last in check order, so every gated check has to wait for one.
    """
    checks = [loc for loc in _V3 if extra_pickups or loc != 611004]
    placements = {slot: {loc: (610000, 3 - slot, 0) for loc in checks} for slot in (1, 2)}
    if oliver_seal:
        placements[1][611033] = (610004, 2, 1)
        placements[2][611033] = (610004, 1, 1)
    features = {"extra_pickups": extra_pickups, "oliver_seal": oliver_seal}
    slot_data = {slot: {"data_version": 3, "features": features} for slot in (1, 2)}
    return placements, slot_data


class UndergroundCatalogTest(unittest.TestCase):
    """#124's data version 3 rooms and the preview fixture each need their own package."""

    def test_package_version_matches_the_room(self):
        rooms.check_catalog("v3-seal", _v3_catalog())
        rooms.check_catalog("seal", {"data_version": 2})
        for room, catalog in (
            ("seal", _v3_catalog()),
            ("a", _v3_catalog()),
            ("v3", {"data_version": 2, "locations": []}),
            ("v3", _v3_catalog(gated=(611003,))),
        ):
            with self.subTest(room=room), self.assertRaises(ValueError):
                rooms.check_catalog(room, catalog)

    def test_33_or_34_checks(self):
        self.assertEqual(len(rooms.active_checks(False)), 33)
        self.assertNotIn(611004, rooms.active_checks(False))
        self.assertEqual(rooms.active_checks(True), _V3)

    def test_both_slots_get_the_rooms_options(self):
        states = {options[1:] for options in rooms.UNDERGROUND_ROOMS.values()}
        self.assertEqual(states, {(False, False), (True, False), (False, True), (True, True)})
        for name in ("Vein", "Script"):
            self.assertIn("  oliver_seal: true\n", player_yaml(name, True, "v3-seal-coin"))
            self.assertIn("  oliver_seal: false\n", player_yaml(name, True, "v3-coin"))

    def test_placements(self):
        for room, (_, extra_pickups, oliver_seal) in rooms.UNDERGROUND_ROOMS.items():
            placements, slot_data = _v3_room(extra_pickups, oliver_seal)
            with self.subTest(room=room):
                rooms.check_underground(room, _NAMES, placements, slot_data)
        placements, slot_data = _v3_room(True, True)
        for change in (
            lambda p, d: p[2].pop(611033),  # a missing check
            lambda p, d: p[1].update({611004: (610004, 2, 1)}),  # a second Seal
            lambda p, d: p[2].update({611033: (610000, 1, 0)}),  # no Seal for Vein
            lambda p, d: p[1].update({611033: (610000, 2, 0), 611026: (610004, 1, 1)}),
            lambda p, d: d[2].update({"data_version": 2}),
            lambda p, d: d[1].update({"features": {"extra_pickups": True, "oliver_seal": False}}),
        ):
            changed = {slot: dict(checks) for slot, checks in placements.items()}
            data = {slot: dict(values) for slot, values in slot_data.items()}
            change(changed, data)
            with self.subTest(change=change), self.assertRaises(ValueError):
                rooms.check_underground("v3-seal-coin", _NAMES, changed, data)


class _FakeServer:
    """MultiServer's answers to the commands the v3 rehearsal sends, with injectable faults."""

    def __init__(self, placements, goal_on_check=None, replay_grants=False):
        self.placements = placements
        self.goal_on_check = goal_on_check
        self.replay_grants = replay_grants
        self.checked = {1: [], 2: []}
        self.items = {1: [], 2: []}
        self.status = {1: 0, 2: 0}
        self.order = []  # (finding slot, location) as the room acknowledged them

    @contextmanager
    def connect(self, port, name, **_options):
        del port
        slot = 1 if name == "Vein" else 2
        inbox = []
        server = self

        class Client:
            """One connection's socket: commands in, the room's answers out."""

            def send(self, command, **args):
                if command == "LocationChecks":
                    new = [loc for loc in args["locations"] if loc not in server.checked[slot]]
                    if server.replay_grants and not new:
                        new = args["locations"][:1]
                    for loc in new:
                        server.checked[slot].append(loc)
                        server.order.append((slot, loc))
                        item, receiver, _ = server.placements[slot][loc]
                        server.items[receiver].append(
                            {"item": item, "location": loc, "player": slot}
                        )
                        if (slot, loc) == server.goal_on_check:
                            server.status[slot] = 30
                    if new:
                        inbox.append({"cmd": "RoomUpdate", "checked_locations": new})
                elif command == "Sync":
                    inbox.append({"cmd": "ReceivedItems", "index": 0, "items": server.items[slot]})
                elif command == "Get":
                    (key,) = args["keys"]
                    inbox.append({"cmd": "Retrieved", "keys": {key: server.status[slot]}})
                elif command == "StatusUpdate":
                    server.status[slot] = args["status"]
                else:
                    raise AssertionError(command)

            def receive(self, cmd, timeout=None):
                del timeout
                while inbox:
                    packet = inbox.pop(0)
                    if packet["cmd"] == cmd:
                        return packet
                raise TimeoutError(cmd)

        server.status[slot] = max(server.status[slot], 5)
        yield Client(), {"team": 0, "slot": slot, "checked_locations": list(self.checked[slot])}


class UndergroundRehearsalTest(unittest.TestCase):
    """The scripted v3 route defers gated checks, stops when stalled and keeps the Goal apart."""

    def rehearse(self, placements, oliver_seal, **faults):
        server = _FakeServer(placements, **faults)
        with (
            mock.patch.object(rooms.ap_test_rig, "connect_player", server.connect),
            mock.patch("sys.stdout"),
        ):
            rooms.rehearse_underground(38281, _NAMES, placements, oliver_seal)
        return server

    def test_gated_checks_wait_for_the_seal(self):
        self.assertEqual(rooms.next_check([611003, 611026, 611027], [], True), 611027)
        self.assertIsNone(rooms.next_check([611003, 611028], [(610000, 611000, 2)], True))
        self.assertEqual(rooms.next_check([611003], [(610004, 611000, 2)], True), 611003)
        self.assertEqual(rooms.next_check([611003, 611027], [], False), 611003)

    def test_both_seal_states(self):
        for extra_pickups, oliver_seal in ((False, False), (True, True)):
            placements, _ = _v3_room(extra_pickups, oliver_seal)
            with self.subTest(oliver_seal=oliver_seal):
                server = self.rehearse(placements, oliver_seal)
                self.assertEqual(server.status, {1: 30, 2: 30})
                for slot in (1, 2):
                    self.assertEqual(sorted(server.checked[slot]), sorted(placements[slot]))
                    if oliver_seal:
                        # Each slot's Seal is the other's 611033: delivered before its gated checks.
                        seal = server.order.index((3 - slot, 611033))
                        gated = [server.order.index((slot, loc)) for loc in _V3_GATED]
                        self.assertLess(seal, min(gated))

    def test_a_route_with_both_seals_behind_the_gates_stalls(self):
        placements, _ = _v3_room(False, True)
        placements[1][611033], placements[1][611026] = placements[1][611026], (610004, 2, 1)
        placements[2][611033], placements[2][611026] = placements[2][611026], (610004, 1, 1)
        with self.assertRaisesRegex(RuntimeError, "stalled"):
            self.rehearse(placements, True)

    def test_oliver_alone_is_not_the_goal(self):
        placements, _ = _v3_room(False, False)
        with self.assertRaisesRegex(RuntimeError, "status 30"):
            self.rehearse(placements, False, goal_on_check=(1, 611003))

    def test_a_replay_that_grants_again_fails(self):
        placements, _ = _v3_room(False, False)
        with self.assertRaisesRegex(RuntimeError, "final checks"):
            self.rehearse(placements, False, replay_grants=True)


if __name__ == "__main__":
    unittest.main()
