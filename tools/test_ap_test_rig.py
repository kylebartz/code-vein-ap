"""Tests for the scripted Archipelago player's packet reader."""

import json
import unittest

from ap_test_rig import Client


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

    def test_refusal_reports_the_server_reason(self):
        client = Client(_Socket([{"cmd": "ConnectionRefused", "errors": ["InvalidSlot"]}]))

        with self.assertRaisesRegex(RuntimeError, "InvalidSlot"):
            client.receive("Connected")


if __name__ == "__main__":
    unittest.main()
