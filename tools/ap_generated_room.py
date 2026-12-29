"""Generate and drive a two-player room from the packaged Code Vein apworld."""

import argparse
import collections
import importlib
import os
from pathlib import Path
import pickle
import shutil
import subprocess
import sys
import tempfile
import zipfile
import zlib

import ap_test_rig

_ROOT = Path(__file__).resolve().parents[1] / "local" / "ap-test-rig"
_PLAYERS = ("Vein", "Script")
_ADD4 = 611000
# The rooms #79 plays: the generator's seed and Vein's extra_pickups option. Each seed was chosen
# because its placements fit the scenarios (`fits`); Script keeps the default option. #113's
# rooms were chosen for Vein's first chest (611002) alone: Awake MJ018 for Vein in `c`, for Script
# in `d`.
ROOMS = {
    "a": (79012, False),
    "b": (79003, True),
    "c": (113005, False),
    "d": (113002, False),
    "swaps": (108009, False),
    "foreign": (123002, False),
}
# Vein's four checks in order (Add4, UC4, first chest, Oliver), from #108 and the
# ChecksFinder spoiler for seed 123002. Compare item and recipient, not just the item pool.
_REWARDS = {
    "swaps": ((610001, 1), (610002, 1), (610000, 1), (610000, 1)),
    "foreign": ((80002, 2), (80002, 2), (80001, 2), (80002, 2)),
}


def check_rewards(room, names, placements):
    """Reject a reward test whose generated placements no longer match its scenario."""
    if room not in _REWARDS:
        return
    expected = dict(enumerate(_REWARDS[room], start=_ADD4))
    actual = {location: (item, slot) for location, (item, slot, _) in placements.items()}
    if names != {1: "Vein", 2: "Script"} or actual != expected:
        raise ValueError(
            f"Room {room} needs Vein 1, Script 2 and {expected}, got {names}, {actual}"
        )


def player_yaml(name, extra_pickups, room=None):
    """A player file like apworld/CodeVein.yaml."""
    if room == "foreign" and name == "Script":
        return "name: Script\ngame: ChecksFinder\nChecksFinder: {}\n"
    options = (
        f"name: {name}\ngame: Code Vein\nCode Vein:\n"
        f"  extra_pickups: {str(extra_pickups).lower()}\n"
        # Ungated: these rooms' placements stay as #79 and #113 chose them (data/README.md).
        "  oliver_seal: false\n"
        "  partner: none\n"
    )
    if room == "swaps":
        options += "  local_items: [Heavy Axe, Juggernaut Sledgehammer, Awake MJ018]\n"
    return options


def _generate(apworld, seed, extra_pickups, out, room=None):
    """Run the pinned generator with the packaged apworld; returns the .archipelago file."""
    upstream = ap_test_rig.upstream_checkout()
    worlds = upstream / "custom_worlds"
    worlds.mkdir(exist_ok=True)
    shutil.copyfile(apworld, worlds / "codevein.apworld")
    players = out / "players"
    players.mkdir(parents=True)
    # The generator numbers slots in file order: Vein is slot 1, Script slot 2, as in the rig.
    for number, name in enumerate(_PLAYERS, 1):
        (players / f"{number}-{name}.yaml").write_text(
            player_yaml(name, extra_pickups and name == "Vein", room), encoding="utf-8"
        )
    log = out / "generate.log"
    with log.open("w", encoding="utf-8") as output:
        status = subprocess.run(
            [
                sys.executable,
                "-E",
                "-s",
                str(upstream / "Generate.py"),
                "--player_files_path",
                str(players),
                "--outputpath",
                str(out),
                "--seed",
                str(seed),
                "--spoiler",
                "2",
            ],
            cwd=upstream,
            env={**os.environ, "SKIP_REQUIREMENTS_UPDATE": "1"},
            stdout=output,
            stderr=subprocess.STDOUT,
            check=False,
        ).returncode
    if status:
        raise RuntimeError(f"Generate.py exited with status {status}; see {log}")
    (archive,) = out.glob("AP_*.zip")
    with zipfile.ZipFile(archive) as contents:
        contents.extractall(out)
    (path,) = out.glob("AP_*.archipelago")
    return path


def read_room(path):
    """The seed name, slot names, placements and slot data of a generated room file."""
    upstream = ap_test_rig.upstream_checkout()
    data = path.read_bytes()
    if data[:1] != b"\x03":
        raise RuntimeError(f"{path} is not format 3 multidata")
    sys.path.insert(0, str(upstream))
    try:
        importlib.import_module("NetUtils")
        room = pickle.loads(zlib.decompress(data[1:]))  # our own generator's output
    finally:
        sys.path.pop(0)
    names = {slot: info.name for slot, info in room["slot_info"].items()}
    return room["seed_name"], names, room["locations"], room["slot_data"]


def scenario(names, placements):
    """What a room offers each #79 scenario, by slot name."""
    slot = {name: number for number, name in names.items()}
    vein, script = slot["Vein"], slot["Script"]
    remote = collections.defaultdict(list)
    for location, (item, receiver, _) in sorted(placements[script].items()):
        if receiver == vein:
            remote[item].append(location)
    add4 = placements[vein].get(_ADD4)
    return {
        "add4": None if add4 is None else (add4[0], names[add4[1]]),
        "remote": dict(remote),
        "collectable": sorted(
            location
            for location, (_, receiver, _) in placements[vein].items()
            if receiver == script and location != _ADD4
        ),
        "active": sorted(placements[vein]),
    }


def fits(summary):
    """Add4 reaches Script, Script sends Vein one item twice, and Script can !collect from Vein."""
    return (
        summary["add4"] is not None
        and summary["add4"][1] == "Script"
        and any(len(locations) >= 2 for locations in summary["remote"].values())
        and bool(summary["collectable"])
    )


def _print_room(path, room=None):
    seed_name, names, placements, slot_data = read_room(path)
    check_rewards(room, names, placements[1])
    summary = scenario(names, placements)
    print(f"Room: {path}", flush=True)
    print(f"Seed name: {seed_name}")
    for number in sorted(placements):
        print(f"Slot {number} {names[number]} slot data: {slot_data[number]}")
        for location, (item, receiver, _) in sorted(placements[number].items()):
            print(f"  {location} -> item {item} for {names[receiver]}")
    print("Vein's active checks:", summary["active"])
    if room in _REWARDS:
        print(f"Verified #108 placements for {room}", flush=True)
        return summary
    print("Add4 (611000): item", summary["add4"])
    print("Script's checks for Vein, by item:", summary["remote"])
    print("Vein's checks Script can !collect:", summary["collectable"])
    print("Fits #79's scenarios:", "yes" if fits(summary) else "no", flush=True)
    return summary


def _status(port, name, game):
    with ap_test_rig.connect_player(port, name, tags=("AP", "Tracker"), game=game) as (
        client,
        connected,
    ):
        # The server answers Sync with the slot's whole list from index 0.
        client.send("Sync")
        try:
            received = client.receive("ReceivedItems", timeout=5)
        except TimeoutError:  # the server sends nothing for an empty list
            received = {"index": 0, "items": []}
        print(name, "slot", connected["slot"])
        print("checked_locations:", sorted(connected["checked_locations"]))
        print("missing_locations:", sorted(connected["missing_locations"]))
        print("slot_data:", connected["slot_data"])
        for offset, item in enumerate(received["items"]):
            index = received["index"] + offset
            print(
                f"ReceivedItems {index}: item",
                item["item"],
                "from location",
                item["location"],
                "found by slot",
                item["player"],
            )


def _collect(port):
    with ap_test_rig.connect_player(port, "Script") as (client, _):
        client.send("Say", text="!collect")
        # The server's replies, until it has been quiet for a moment.
        while True:
            try:
                packet = client.receive("PrintJSON", timeout=2)
            except (RuntimeError, TimeoutError):
                break
            print("".join(part.get("text", "") for part in packet.get("data", [])), flush=True)


def _serve(port, room, apworld):
    seed, extra_pickups = ROOMS[room]
    run = Path(tempfile.mkdtemp(prefix=f"generated-{room}-", dir=_ROOT))
    path = _generate(apworld, seed, extra_pickups, run, room)
    _print_room(path, room)
    # `!collect` is permitted before goal for the server-only check (docs/scope.md).
    options = ("--collect_mode", "enabled", "--release_mode", "disabled")
    with ap_test_rig.serve_room(port, path, run, options) as (served, process):
        print(f"Endpoint: ws://127.0.0.1:{served}", flush=True)
        if process.wait():
            raise RuntimeError(f"MultiServer exited with status {process.returncode}")


def main():
    """Parse the command and report operational errors at the CLI boundary."""
    parser = argparse.ArgumentParser(
        description=__doc__,
        epilog="Use the rig's virtual environment and pinned checkout (tools/README.md).",
    )
    commands = parser.add_subparsers(dest="command", required=True)
    generate = commands.add_parser("generate", help="generate a room and print its placements")
    serve = commands.add_parser("serve", help="generate a fresh room and serve it; Ctrl-C stops")
    for command in (generate, serve):
        command.add_argument("--room", choices=ROOMS, default="a")
        command.add_argument("--apworld", type=Path, required=True, help="the packaged apworld")
    generate.add_argument("--seed", type=int, help="another generator seed, to look for a room")
    serve.add_argument("--port", type=int, default=0, help="loopback port (default: a free one)")
    check = commands.add_parser("check", help="send one of Script's checks")
    check.add_argument("location", type=int)
    commands.add_parser("collect", help="Script says !collect")
    status = commands.add_parser("status", help="a slot's checked locations and receipts")
    status.add_argument("slot", choices=_PLAYERS)
    status.add_argument("--game", choices=("Code Vein", "ChecksFinder"), default="Code Vein")
    for command in (check, commands.choices["collect"], status):
        command.add_argument("--port", type=int, default=38281)
    args = parser.parse_args()

    try:
        if args.command == "generate":
            seed, extra_pickups = ROOMS[args.room]
            out = Path(tempfile.mkdtemp(prefix=f"generated-{args.room}-", dir=_ROOT))
            path = _generate(args.apworld, args.seed or seed, extra_pickups, out, args.room)
            _print_room(path, args.room)
        elif args.command == "serve":
            _serve(args.port, args.room, args.apworld)
        elif args.command == "check":
            with ap_test_rig.connect_player(args.port, "Script") as (client, connected):
                ap_test_rig.check(client, connected, args.location)
        elif args.command == "collect":
            _collect(args.port)
        else:
            _status(args.port, args.slot, args.game)
    except KeyboardInterrupt:
        return 130
    except (OSError, ImportError, RuntimeError, ValueError, KeyError) as error:
        print(f"AP generated room: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
