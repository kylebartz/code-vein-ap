"""Tests for the scripted Archipelago player's packet reader."""

import json
import unittest

from ap_test_rig import Client
from ap_test_rig import room_contents


class _Socket:
    """Supply a server frame as received by the client."""

    def __init__(self, frame):
        self._frames = iter([json.dumps(frame)])

    def recv(self, *, timeout):
        if timeout <= 0:
            raise TimeoutError
        return next(self._frames)


class ClientTest(unittest.TestCase):
    """Check observable packet handling without a server or third-party packages."""

    def test_connected_and_receipts_can_share_one_frame(self):
        receipt = {"item": 83, "location": 12, "player": 2, "flags": 0}
        client = Client(
            _Socket(
                [
                    {"cmd": "Connected", "slot": 1},
                    {"cmd": "ReceivedItems", "index": 0, "items": [receipt]},
                ]
            )
        )

        self.assertEqual(client.receive("Connected")["slot"], 1)
        self.assertEqual(client.receive("ReceivedItems")["items"], [receipt])

    def test_wrong_websocket_service_reports_invalid_packet_array(self):
        for frame in (42, {"cmd": "RoomInfo"}, ["RoomInfo"], [{"status": "ready"}]):
            with self.subTest(frame=frame):
                client = Client(_Socket(frame))
                with self.assertRaisesRegex(RuntimeError, "expected Archipelago command array"):
                    client.receive("RoomInfo")

    def test_elapsed_receive_deadline_is_a_timeout(self):
        with self.assertRaises(TimeoutError):
            Client(_Socket([])).receive("PrintJSON", timeout=0)

    def test_refusal_reports_the_server_reason(self):
        client = Client(_Socket([{"cmd": "ConnectionRefused", "errors": ["InvalidSlot"]}]))

        with self.assertRaisesRegex(RuntimeError, "InvalidSlot"):
            client.receive("Connected")


class RoomTest(unittest.TestCase):
    """Check the fixtures against the tables in tools/README.md."""

    def test_canonical_room_is_the_fixed_19_room(self):
        items, locations, placements, slot_data = room_contents("canonical")

        self.assertEqual(items, {"Test Consumable": 590001, "Test Own Reward": 590002})
        self.assertEqual(sorted(locations.values()), [591001, 591002, 591003])
        self.assertEqual(
            placements,
            {1: {591001: (590002, 1, 0)}, 2: {591002: (590001, 1, 0), 591003: (590001, 1, 0)}},
        )
        self.assertEqual(slot_data, {})

    def test_extended_rooms_add_the_factors_and_the_limited_stack(self):
        for fixture, option in (("manual", 0), ("auto", 1)):
            with self.subTest(fixture=fixture):
                items, locations, placements, slot_data = room_contents(fixture)

                self.assertEqual(slot_data, {"auto_use_regen_factors": option})
                self.assertEqual(sorted(items.values()), list(range(590001, 590006)))
                self.assertEqual(sorted(locations.values()), list(range(591001, 591009)))
                self.assertEqual(placements[1], {591001: (590002, 1, 0)})
                self.assertEqual(
                    {location: entry[0] for location, entry in placements[2].items()},
                    {
                        591002: 590001,
                        591003: 590001,
                        591004: 590003,
                        591005: 590003,
                        591006: 590004,
                        591007: 590005,
                        591008: 590005,
                    },
                )


if __name__ == "__main__":
    unittest.main()
