"""Serve repeatable Archipelago packet sequences on a local WebSocket."""

import argparse
import json
from pathlib import Path
import time

from websockets.exceptions import ConnectionClosed
from websockets.sync.server import serve

CATALOG = json.loads(
    (Path(__file__).resolve().parents[2] / "data/catalog.json").read_text(encoding="utf-8")
)
VERSION = {"major": 0, "minor": 6, "build": 6, "class": "Version"}
GAME = "Code Vein"
PLAYER = "Tracker"
PLAYERS = [{"class": "NetworkPlayer", "team": 0, "slot": 1, "alias": PLAYER, "name": PLAYER}]
PACKAGE = {
    "item_name_to_id": {row["name"]: row["id"] for row in CATALOG["items"]},
    "location_name_to_id": {row["name"]: row["id"] for row in CATALOG["locations"]},
    "checksum": "underground-preview",
}
AWAKE = {"item": 610000, "location": 611000, "player": 1, "flags": 0}
AWAKE_AGAIN = {"item": 610000, "location": 611001, "player": 1, "flags": 0}
COIN = {"item": 610003, "location": 611004, "player": 1, "flags": 0}
# Each room: its seed, slot data features, checked and missing locations, and packets after
# Connected. The default room replays overlapping receipt history and then checks the chest.
ROOMS = {
    "default": {
        "seed": "underground-default",
        "extra": False,
        "checked": [611000],
        "missing": [611001, 611002, 611003],
        "after": [
            ("ReceivedItems", {"index": 0, "items": [AWAKE]}),
            ("ReceivedItems", {"index": 0, "items": [AWAKE, AWAKE_AGAIN]}),
            ("ReceivedItems", {"index": 1, "items": [AWAKE_AGAIN]}),
            ("RoomUpdate", {"checked_locations": [611002]}),
        ],
    },
    "reconnect": {
        "seed": "underground-default",
        "extra": False,
        "checked": [611000, 611002],
        "missing": [611001, 611003],
        "after": [("ReceivedItems", {"index": 0, "items": [AWAKE, AWAKE_AGAIN]})],
    },
    "extra": {
        "seed": "underground-extra",
        "extra": True,
        "checked": [611001],
        "missing": [611000, 611002, 611003, 611004],
        "after": [("ReceivedItems", {"index": 0, "items": [COIN]})],
    },
    "incompatible": {
        "seed": "underground-incompatible",
        "extra": False,
        "data_version": 99,
        "checked": [611000],
        "missing": [611001, 611002, 611003],
        "after": [("ReceivedItems", {"index": 0, "items": [AWAKE]})],
    },
}
# The sequence scenario serves these rooms to successive connections of one tracker, holding
# each for the given seconds before closing it: reconnect, seed change, bad data, recovery.
SEQUENCE = [("default", 10), ("reconnect", 8), ("extra", 8), ("incompatible", 8), ("extra", None)]
# A delay before the default room's RoomUpdate, so the change is visible on its own.
UPDATE_DELAY = 4


def send(connection, command, **fields):
    connection.send(json.dumps([{"cmd": command, **fields}]))


def room_info(connection, room):
    send(
        connection,
        "RoomInfo",
        version=VERSION,
        generator_version=VERSION,
        tags=["AP"],
        password=False,
        permissions={},
        hint_cost=10,
        location_check_points=1,
        games=[GAME],
        datapackage_checksums={GAME: PACKAGE["checksum"]},
        seed_name=room["seed"],
        time=0,
    )


def connected(connection, room):
    send(
        connection,
        "Connected",
        team=0,
        slot=1,
        players=PLAYERS,
        slot_info={"1": {"name": PLAYER, "game": GAME, "type": 1, "group_members": []}},
        checked_locations=room["checked"],
        missing_locations=room["missing"],
        slot_data={
            "slot_data_version": 1,
            "data_version": room.get("data_version", 2),
            "goal": "oliver",
            "features": {"extra_pickups": room["extra"], "oliver_seal": room.get("seal", False)},
        },
    )


def run_room(connection, name, hold):
    """Answer one connection with a room; close it after hold seconds (None: never)."""
    room = ROOMS[name]
    room_info(connection, room)
    deadline = None if hold is None else time.monotonic() + hold
    pending, started = [], 0.0
    while deadline is None or time.monotonic() < deadline:
        try:
            message = connection.recv(timeout=0.2)
        except TimeoutError:
            message = None
        except ConnectionClosed:
            return
        for packet in json.loads(message) if message else []:
            if packet["cmd"] == "GetDataPackage":
                send(connection, "DataPackage", data={"games": {GAME: PACKAGE}})
            elif packet["cmd"] == "Connect":
                connected(connection, room)
                pending = list(room["after"])
                started = time.monotonic()
                print(f"Sent {name} snapshot", flush=True)
        while pending:
            command, fields = pending[0]
            if command == "RoomUpdate" and time.monotonic() - started < UPDATE_DELAY:
                break
            send(connection, command, **fields)
            pending.pop(0)
            if command == "RoomUpdate":
                print(f"Sent {name} room update", flush=True)
    print(f"Closed {name}", flush=True)
    connection.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scenario", choices=[*ROOMS, "sequence"])
    parser.add_argument("port", type=int)
    args = parser.parse_args()
    queue = list(SEQUENCE) if args.scenario == "sequence" else []

    def handler(connection):
        if args.scenario != "sequence":
            run_room(connection, args.scenario, None)
        else:
            run_room(connection, *(queue.pop(0) if len(queue) > 1 else queue[0]))

    with serve(handler, "127.0.0.1", args.port) as server:
        print(f"Ready on 127.0.0.1:{args.port}", flush=True)
        server.serve_forever()


if __name__ == "__main__":
    main()
