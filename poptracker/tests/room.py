"""Serve repeatable Archipelago packet sequences on a local WebSocket."""

import argparse
import json
from pathlib import Path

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


def send(connection, command, **fields):
    connection.send(json.dumps([{"cmd": command, **fields}]))


def run_room(connection, scenario):
    """Replay history, including overlapping indices and an incremental room check."""
    extra = scenario == "extra"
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
        seed_name=f"underground-{scenario}",
        time=0,
    )
    for message in connection:
        for packet in json.loads(message):
            if packet["cmd"] == "GetDataPackage":
                send(connection, "DataPackage", data={"games": {GAME: PACKAGE}})
            elif packet["cmd"] == "Connect":
                send(
                    connection,
                    "Connected",
                    team=0,
                    slot=1,
                    players=PLAYERS,
                    slot_info={"1": {"name": PLAYER, "game": GAME, "type": 1, "group_members": []}},
                    checked_locations=[611001] if extra else [611000],
                    missing_locations=[611000, 611002, 611003, 611004]
                    if extra
                    else [611001, 611002, 611003],
                    slot_data={
                        "slot_data_version": 1,
                        "data_version": 99 if scenario == "incompatible" else 1,
                        "goal": "oliver",
                        "features": {"extra_pickups": extra},
                    },
                )
                base = [{"item": 610000, "location": 611000, "player": 1, "flags": 0}]
                duplicate = {"item": 610000, "location": 611001, "player": 1, "flags": 0}
                coin = {"item": 610003, "location": 611004, "player": 1, "flags": 0}
                send(connection, "ReceivedItems", index=0, items=[coin] if extra else base)
                if not extra:
                    send(connection, "ReceivedItems", index=0, items=[*base, duplicate])
                    send(connection, "ReceivedItems", index=1, items=[duplicate])
                    send(connection, "RoomUpdate", checked_locations=[611002])
                print(f"Sent {scenario} snapshot and replay", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scenario", choices=["default", "extra", "incompatible"])
    parser.add_argument("port", type=int)
    args = parser.parse_args()
    with serve(
        lambda connection: run_room(connection, args.scenario), "127.0.0.1", args.port
    ) as server:
        print(f"Ready on 127.0.0.1:{args.port}", flush=True)
        server.serve_forever()
