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
# in `d`. `seal` is #125's rehearsal: the first seed from 125001 that puts Vein's Seal in Script's
# world and gives no Vein check its own vanilla award.
ROOMS = {
    "a": (79012, False),
    "b": (79003, True),
    "c": (113005, False),
    "d": (113002, False),
    "swaps": (108009, False),
    "foreign": (123002, False),
    "seal": (125004, True),
}
# Each slot's checks in order from 611000 (Add4, UC4, first chest, Oliver, Coin) as (item,
# recipient): from #108, the ChecksFinder spoiler for seed 123002 and the spoiler for seed 125004
# (research/ap-test-rig.md). Compare item and recipient, not just the item pool.
_REWARDS = {
    "swaps": {1: ((610001, 1), (610002, 1), (610000, 1), (610000, 1))},
    "foreign": {1: ((80002, 2), (80002, 2), (80001, 2), (80002, 2))},
    "seal": {
        1: ((610000, 2), (610002, 2), (610000, 1), (610003, 1), (610002, 1)),
        2: ((610001, 2), (610001, 1), (610004, 1), (610000, 2)),
    },
}
# The seal rehearsal's server state at the end of the route: each slot's checked locations and
# receipts (item, location, finding slot) by index (research/ap-test-rig.md#loopback-run).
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


def check_rewards(room, names, placements):
    """Reject a reward test whose generated placements no longer match its scenario."""
    if room not in _REWARDS:
        return
    if names != {1: "Vein", 2: "Script"}:
        raise ValueError(f"Room {room} needs Vein 1 and Script 2, got {names}")
    for slot, rewards in _REWARDS[room].items():
        expected = dict(enumerate(rewards, start=_ADD4))
        actual = {location: (item, to) for location, (item, to, _) in placements[slot].items()}
        if actual != expected:
            raise ValueError(f"Room {room} needs {expected} in slot {slot}, got {actual}")


def check_ledgers(ledgers):
    """Reject a seal rehearsal whose final checks or receipts differ from the route's."""
    if ledgers != _SEAL_LEDGERS:
        raise ValueError(f"Seal rehearsal needs {_SEAL_LEDGERS}, got {ledgers}")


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
    if room == "seal" and name == "Vein":
        options = options.replace("oliver_seal: false", "oliver_seal: true")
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
    check_rewards(room, names, placements)
    summary = scenario(names, placements)
    print(f"Room: {path}", flush=True)
    print(f"Seed name: {seed_name}")
    for number in sorted(placements):
        print(f"Slot {number} {names[number]} slot data: {slot_data[number]}")
        for location, (item, receiver, _) in sorted(placements[number].items()):
            print(f"  {location} -> item {item} for {names[receiver]}")
    print("Vein's active checks:", summary["active"])
    if room in _REWARDS:
        print(f"Verified the expected placements for {room}", flush=True)
        return summary
    print("Add4 (611000): item", summary["add4"])
    print("Script's checks for Vein, by item:", summary["remote"])
    print("Vein's checks Script can !collect:", summary["collectable"])
    print("Fits #79's scenarios:", "yes" if fits(summary) else "no", flush=True)
    return summary


def _ledger(port, name, game="Code Vein"):
    """A slot's `Connected` and receipt packets, including the server's starting index."""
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
    return connected, received


def _status(port, name, game):
    connected, received = _ledger(port, name, game)
    print(name, "slot", connected["slot"])
    print("checked_locations:", sorted(connected["checked_locations"]))
    print("missing_locations:", sorted(connected["missing_locations"]))
    print("slot_data:", connected["slot_data"])
    for index, item in enumerate(received["items"], start=received["index"]):
        print(
            f"ReceivedItems {index}: item",
            item["item"],
            "from location",
            item["location"],
            "found by slot",
            item["player"],
        )


def _goals(client, connected):
    """Count this player's Goal broadcasts until 2 s of silence (MultiServer.py)."""
    while True:
        try:
            client.receive("PrintJSON", timeout=2)
        except TimeoutError:
            return client.goals[connected["team"], connected["slot"]]


def _resend(client, locations, new):
    """The game's whole check log after a reconnect; the server acknowledges only `new`."""
    client.send("LocationChecks", locations=locations)
    received = client.receive("RoomUpdate")["checked_locations"]
    if received != new:
        raise RuntimeError(f"resent {locations}: expected {new} acknowledged, got {received}")


def rehearse_route(port):
    """The seal room's route with scripted players in its order (research/ap-test-rig.md)."""
    connect = ap_test_rig.connect_player
    with connect(port, "Script") as (script, script_connected):
        with connect(port, "Vein") as (vein, connected):
            for location in (611002, 611004):  # steps 1 and 2: first chest, Coin
                ap_test_rig.check(vein, connected, location)
        print("R1: Vein disconnected; Add4 waits in the game", flush=True)
        ap_test_rig.check(script, script_connected, 611001)  # step 3: Heavy Axe for Vein
        with connect(port, "Vein") as (vein, connected):
            print("R2: Vein reconnected", flush=True)
            _resend(vein, [611002, 611004, 611000], [611000])
            ap_test_rig.check(vein, connected, 611001)  # step 4: UC4
            ap_test_rig.check(script, script_connected, 611002)  # step 6: the Seal
            ap_test_rig.check(vein, connected, 611003)  # step 7: Oliver, then the goal
            if vein.goals[connected["team"], connected["slot"]]:
                raise RuntimeError("early Goal before the Oliver acknowledgement")
            vein.send("StatusUpdate", status=30)
            if _goals(vein, connected) != 1:
                raise RuntimeError("expected one Goal broadcast after Oliver")
        with connect(port, "Vein") as (vein, connected):  # step 9: the cold Continue's replay
            print("Cold Continue: Vein resends its log and its goal", flush=True)
            vein.send("LocationChecks", locations=sorted(_SEAL_LEDGERS["Vein"][0]))
            vein.send("StatusUpdate", status=30)
            if _goals(vein, connected):
                raise RuntimeError("the cold Continue's replay broadcast a second Goal")
        # Script stays connected across both reconnects and witnesses all three legs.
        if _goals(script, connected) != 1:
            raise RuntimeError("expected one Goal across the whole rehearsal")
    ledgers = {}
    for name in _PLAYERS:
        connected, received = _ledger(port, name)
        index = received["index"]
        if index != 0:
            raise RuntimeError(f"{name}: expected receipts from index 0, got {index}")
        items = received["items"]
        receipts = [(item["item"], item["location"], item["player"]) for item in items]
        ledgers[name] = (sorted(connected["checked_locations"]), receipts)
    check_ledgers(ledgers)
    print("Rehearsal matched the route's final state:", ledgers, flush=True)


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


def _serve(port, room, apworld, rehearse=False):
    seed, extra_pickups = ROOMS[room]
    run = Path(tempfile.mkdtemp(prefix=f"generated-{room}-", dir=_ROOT))
    path = _generate(apworld, seed, extra_pickups, run, room)
    _print_room(path, room)
    # `!collect` is permitted before goal for the server-only check (docs/scope.md).
    options = ("--collect_mode", "enabled", "--release_mode", "disabled")
    with ap_test_rig.serve_room(port, path, run, options) as (served, process):
        print(f"Endpoint: ws://127.0.0.1:{served}", flush=True)
        if rehearse:
            rehearse_route(served)
        elif process.wait():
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
    rehearse = commands.add_parser(
        "rehearse", help="play #125's route in a fresh seal room with scripted players, then stop"
    )
    rehearse.add_argument("--apworld", type=Path, required=True, help="the packaged apworld")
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
        elif args.command == "rehearse":
            _serve(0, "seal", args.apworld, rehearse=True)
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
