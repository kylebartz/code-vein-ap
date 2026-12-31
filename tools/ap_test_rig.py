"""Run a deterministic two-slot Archipelago room for M3 delivery testing."""

import argparse
import collections
import contextlib
import hashlib
import importlib
import json
import os
from pathlib import Path
import pickle
import re
import subprocess
import sys
import tempfile
import time
import zlib

_ROOT = Path(__file__).resolve().parents[1] / "local" / "ap-test-rig"
_HOST = "127.0.0.1"
_VERSION = (0, 6, 8)
_SEED = "CodeVeinDelivery"
_GAME = "Code Vein"
_SLOTS = ("Vein", "Script")
_STACK = 590001
_OWN = 590002
_ACTIVATION = 590003
_EXTENSION = 590004
_LIMITED = 590005
_PICKUP = 591001
_SENDS = (591002, 591003)
# Script's further checks in the manual and auto rooms, in the order #18 sends them.
_EXTENDED = {
    591004: _ACTIVATION,
    591005: _ACTIVATION,
    591006: _EXTENSION,
    591007: _LIMITED,
    591008: _LIMITED,
}
# The room's `auto_use_regen_factors` option; canonical is #19's room with no slot data.
_FIXTURES = {"canonical": None, "manual": 0, "auto": 1}
_TIMEOUT = 20


def _sends(fixture):
    """Script's locations and the item each sends Vein."""
    sends = dict.fromkeys(_SENDS, _STACK)
    if fixture != "canonical":
        sends.update(_EXTENDED)
    return sends


def room_contents(fixture):
    """The data package, placements and slot data of a fixture, as plain data."""
    items = {"Test Consumable": _STACK, "Test Own Reward": _OWN}
    locations = {"Own Pickup": _PICKUP, "Send First": _SENDS[0], "Send Second": _SENDS[1]}
    slot_data = {}
    if fixture != "canonical":
        items |= {
            "Test Activation Factor": _ACTIVATION,
            "Test Extension Factor": _EXTENSION,
            "Test Limited Stack": _LIMITED,
        }
        locations |= {
            "Send Activation": 591004,
            "Send Activation Again": 591005,
            "Send Extension": 591006,
            "Send Limited": 591007,
            "Send Limited Again": 591008,
        }
        slot_data = {"auto_use_regen_factors": _FIXTURES[fixture]}
    placements = {
        1: {_PICKUP: (_OWN, 1, 0)},
        2: {location: (item, 1, 0) for location, item in _sends(fixture).items()},
    }
    return items, locations, placements, slot_data


def _write_room(path, upstream, fixture):
    """Write format 3 multidata using upstream's NetworkSlot serialization."""
    sys.path.insert(0, str(upstream))
    try:
        net = importlib.import_module("NetUtils")
    finally:
        sys.path.pop(0)

    items, locations, placements, slot_data = room_contents(fixture)
    package = {
        "item_name_groups": {},
        "item_name_to_id": items,
        "location_name_groups": {},
        "location_name_to_id": locations,
    }
    package["checksum"] = hashlib.sha1(net.encode(package).encode("utf-8")).hexdigest()
    room = {
        "seed_name": _SEED,
        "version": _VERSION,
        "minimum_versions": {"server": _VERSION, "clients": {1: (0, 5, 0), 2: (0, 5, 0)}},
        "slot_info": {
            slot: net.NetworkSlot(name, _GAME, net.SlotType.player)
            for slot, name in enumerate(_SLOTS, 1)
        },
        "connect_names": {name: (0, slot) for slot, name in enumerate(_SLOTS, 1)},
        "locations": placements,
        "slot_data": {1: slot_data, 2: {}},
        "er_hint_data": {},
        "precollected_items": {},
        "precollected_hints": {},
        "datapackage": {_GAME: package},
    }
    path.write_bytes(b"\x03" + zlib.compress(pickle.dumps(room, protocol=4)))


def _wait_for_listener(process, log_path):
    deadline = time.monotonic() + _TIMEOUT
    while time.monotonic() < deadline:
        if process.poll() is not None:
            raise RuntimeError(f"MultiServer exited with status {process.returncode}")
        log = log_path.read_text(encoding="utf-8")
        match = re.search(r"server listening on 127\.0\.0\.1:(\d+)\b", log)
        if match:
            return int(match[1])
        time.sleep(0.05)
    raise RuntimeError("Timed out waiting for MultiServer to listen")


def _stop_server(process):
    if process.poll() is None:
        with contextlib.suppress(BrokenPipeError):
            process.stdin.write("/exit\n")
            process.stdin.flush()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
            raise RuntimeError("MultiServer did not stop after /exit") from None


def upstream_checkout():
    """The pinned Archipelago checkout the rig runs."""
    upstream = _ROOT / "upstream"
    if not (upstream / "MultiServer.py").is_file():
        raise RuntimeError(f"Install the pinned Archipelago checkout in {upstream}")
    return upstream


@contextlib.contextmanager
def _server(port, fixture):
    upstream = upstream_checkout()
    run = Path(tempfile.mkdtemp(prefix="run-", dir=_ROOT))
    room = run / "delivery.archipelago"
    print(f"Fixture: {fixture}", flush=True)
    _write_room(room, upstream, fixture)
    with serve_room(port, room, run) as served:
        yield served


@contextlib.contextmanager
def serve_room(port, room, run, options=()):
    """Run MultiServer on `room` in the run folder `run`, with extra command-line `options`."""
    upstream = upstream_checkout()
    log_path = run / "server.log"
    print(f"Server transcript: {log_path}", flush=True)
    (run / "host.yaml").write_text("server_options: {}\n", encoding="utf-8")
    args = [
        sys.executable,
        "-E",
        "-s",
        "-u",
        str(upstream / "MultiServer.py"),
        str(room),
        "--host",
        _HOST,
        "--port",
        str(port),
        "--disable_save",
        "--log_network",
        *options,
    ]
    with log_path.open("w", encoding="utf-8") as log:
        with subprocess.Popen(
            args,
            cwd=run,
            env={**os.environ, "SKIP_REQUIREMENTS_UPDATE": "1"},
            stdin=subprocess.PIPE,
            stdout=log,
            stderr=subprocess.STDOUT,
            text=True,
            encoding="utf-8",
        ) as process:
            try:
                yield _wait_for_listener(process, log_path), process
            finally:
                _stop_server(process)


class Client:
    """Read command arrays without discarding later packets in the same frame."""

    def __init__(self, socket):
        self._socket = socket
        self._packets = collections.deque()
        # A Goal can precede a check acknowledgement in the same frame. Keep its count
        # even when receive is looking for the acknowledgement (research/ap-test-rig.md).
        self.goals = collections.Counter()

    def send(self, cmd, **fields):
        """Send a single command in an Archipelago packet array."""
        self._socket.send(json.dumps([{"cmd": cmd, **fields}]))

    def receive(self, cmd, timeout=_TIMEOUT):
        """Read through server notifications to the requested command."""
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if not self._packets:
                frame = self._socket.recv(timeout=max(0, deadline - time.monotonic()))
                packets = json.loads(frame)
                if not isinstance(packets, list) or any(
                    not isinstance(packet, dict) or not isinstance(packet.get("cmd"), str)
                    for packet in packets
                ):
                    raise RuntimeError("expected Archipelago command array from MultiServer")
                self._packets.extend(packets)
                continue
            packet = self._packets.popleft()
            if packet["cmd"] == "PrintJSON" and packet.get("type") == "Goal":
                self.goals[packet["team"], packet["slot"]] += 1
            if packet["cmd"] == cmd:
                return packet
            if packet["cmd"] in ("ConnectionRefused", "InvalidPacket"):
                raise RuntimeError(f"MultiServer rejected command: {packet}")
        raise TimeoutError(f"Timed out waiting for {cmd}")


@contextlib.contextmanager
def _connect(port, slot):
    with connect_player(port, _SLOTS[slot - 1], _SEED, uuid=f"code-vein-delivery-{slot}") as (
        client,
        connected,
    ):
        _expect("slot", connected["slot"], slot)
        yield client, connected


@contextlib.contextmanager
def connect_player(port, name, seed=None, tags=("AP",), uuid="", *, game=_GAME):
    """Connect to a room on the loopback port as `name`; `seed`, if given, must be the room's."""
    connect = importlib.import_module("websockets.sync.client").connect
    websocket_error = importlib.import_module("websockets.exceptions").WebSocketException
    try:
        with connect(f"ws://{_HOST}:{port}", open_timeout=_TIMEOUT, close_timeout=2) as socket:
            yield _handshake(socket, name, seed, tags, uuid, game=game)
    except websocket_error as error:
        raise RuntimeError(f"WebSocket error for {name}: {error}") from error


def _handshake(socket, name, seed, tags, uuid, *, game):
    """Connect as a real player, with the same receipt stream as gml::archipelago::Client."""
    client = Client(socket)
    room = client.receive("RoomInfo")
    if seed is not None:
        _expect("seed", room["seed_name"], seed)
    version = room["version"]
    _expect("server version", tuple(version[key] for key in ("major", "minor", "build")), _VERSION)
    client.send(
        "Connect",
        name=name,
        game=game,
        password=None,
        uuid=uuid or f"code-vein-room-{name}",
        tags=list(tags),
        items_handling=7,
        version={"major": 0, "minor": 6, "build": 8, "class": "Version"},
    )
    return client, client.receive("Connected")


def _expect(label, actual, expected):
    if actual != expected:
        raise RuntimeError(f"{label}: expected {expected!r}, got {actual!r}")


def check(client, connected, location):
    if location in connected["checked_locations"]:
        raise RuntimeError(f"Location {location} is already checked; start a fresh room to replay")
    client.send("LocationChecks", locations=[location])
    _expect("check acknowledgement", client.receive("RoomUpdate")["checked_locations"], [location])
    print(f"Checked location {location}", flush=True)


def _receipts(client, index, expected):
    packet = client.receive("ReceivedItems")
    _expect("receipt start index", packet["index"], index)
    actual = [(item["item"], item["location"], item["player"]) for item in packet["items"]]
    _expect("receipts (item, location, finder)", actual, expected)
    print(f"ReceivedItems index={index}: {actual}", flush=True)


def _smoke(port, fixture):
    remote = [(_STACK, location, 2) for location in _SENDS]
    extended = (
        []
        if fixture == "canonical"
        else [(item, location, 2) for location, item in _EXTENDED.items()]
    )
    own = (_OWN, _PICKUP, 1)
    with _connect(port, 1) as (vein, vein_state), _connect(port, 2) as (bot, bot_state):
        vein.send("GetDataPackage", games=[_GAME])
        package = vein.receive("DataPackage")["data"]["games"][_GAME]
        _expect(
            "stackable item in data package", package["item_name_to_id"]["Test Consumable"], _STACK
        )
        vein.send("LocationScouts", locations=[_PICKUP], create_as_hint=0)
        (scouted,) = vein.receive("LocationInfo")["locations"]
        _expect(
            "own pickup scout (item, location, receiver)",
            (scouted["item"], scouted["location"], scouted["player"]),
            own,
        )
        _expect("initial checked locations", vein_state["checked_locations"], [])
        _expect("slot data", vein_state["slot_data"], room_contents(fixture)[3])

        for index, (location, receipt) in enumerate(zip(_SENDS, remote, strict=True)):
            check(bot, bot_state, location)
            _receipts(vein, index, [receipt])
        # Own-world pickup is driven by the receiving slot, as it will be in #18.
        vein.send("LocationChecks", locations=[_PICKUP])
        _receipts(vein, 2, [own])
        _expect(
            "own check acknowledgement", vein.receive("RoomUpdate")["checked_locations"], [_PICKUP]
        )
        # The extended rooms' sends follow the own pickup, at indices 3 onwards.
        for index, receipt in enumerate(extended, 3):
            check(bot, bot_state, receipt[1])
            _receipts(vein, index, [receipt])

    with _connect(port, 1) as (vein, state):
        _expect("reconnected checked locations", state["checked_locations"], [_PICKUP])
        _receipts(vein, 0, [*remote, own, *extended])


def main():
    """Parse the command and report operational errors at the CLI boundary."""
    parser = argparse.ArgumentParser(
        description=__doc__,
        epilog=(
            "Use the virtual environment from tools/README.md with "
            "tools/ap_test_rig_requirements.txt (including websockets 13.1). "
            "Serve and smoke also need the pinned Archipelago 0.6.8 checkout in "
            "local/ap-test-rig/upstream."
        ),
    )
    commands = parser.add_subparsers(dest="command", required=True)
    for name, help_text in (
        ("smoke", "start a fresh room and verify the full delivery sequence"),
        ("serve", "start a fresh room for #18; stop it with Ctrl-C"),
        ("check", "send one of the second slot's checks"),
    ):
        command = commands.add_parser(name, help=help_text)
        command.add_argument(
            "--port",
            type=int,
            default=38281 if name == "check" else 0,
            help="loopback port (serve/smoke default: choose a free port)",
        )
        if name == "check":
            command.add_argument("location", type=int, choices=[*_SENDS, *_EXTENDED])
        else:
            command.add_argument(
                "--fixture",
                choices=_FIXTURES,
                default="canonical",
                help="canonical is #19's room; manual and auto add Regen factors and a limited "
                "stack, with the room's Regen option off or on (development only)",
            )
    args = parser.parse_args()

    if not 0 <= args.port <= 65535 or (args.command == "check" and args.port == 0):
        parser.error("port must be between 1 and 65535, or 0 for serve/smoke")

    try:
        if args.command == "check":
            with _connect(args.port, 2) as (bot, state):
                check(bot, state, args.location)
        else:
            with _server(args.port, args.fixture) as (port, process):
                print(f"Endpoint: ws://{_HOST}:{port}", flush=True)
                if args.command == "smoke":
                    _smoke(port, args.fixture)
                elif process.wait():
                    raise RuntimeError(f"MultiServer exited with status {process.returncode}")
    except KeyboardInterrupt:
        return 130
    except (OSError, ImportError, RuntimeError, ValueError, KeyError) as error:
        print(f"AP test rig: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
