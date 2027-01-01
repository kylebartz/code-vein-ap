"""Prepare and rehearse the focused Underground trial (#124) from a packaged v3 apworld.

The trial isolates the mod's withholding: Vein takes six placements whose rewards all belong to
Script, so a Vein inventory change at any of them is a vanilla award that leaked. Script then
delivers a bundle, the map and a veil to Vein, one at a time. `plan` checks a generated room
against that and prints the game sheet; `rehearse` plays the route with scripted players on a
pristine server and checks the server's ledgers against the oracle.
"""

import argparse
import contextlib
from pathlib import Path
import shutil
import sys
import tempfile

import ap_generated_room
import ap_test_rig

_ROOT = Path(__file__).resolve().parents[1] / "local" / "ap-test-rig"
_VEIN, _SCRIPT = 1, 2
_NAMES = {_VEIN: "Vein", _SCRIPT: "Script"}
# The room's options for both slots: Coin off, Seal off, no partner (33 checks each).
_SLOT_DATA = {
    "slot_data_version": 1,
    "data_version": 3,
    "goal": "oliver",
    "features": {"extra_pickups": False, "oliver_seal": False},
    "partner": "none",
}
_COIN = 611004
_LOCATIONS = frozenset(range(611000, 611034)) - {_COIN}
# Vein's five ground targets (data/underground.json): C (Regen Inducer x5), C5 (Chemical Light
# x10), R3 (Regen Extension Factor), UC5 (the map) and UC7 (Vivifier).
GROUND_TARGETS = (611008, 611018, 611023, 611026, 611028)
# The veil chest: Blue Hounds' (611030), or Queenslayer Thorn's (611029) where Blue Hounds' holds
# a Vein item.
VEIL_CHESTS = (611030, 611029)
# w39-rehearsal's first full match for this trial (its bounded search; tools/ap_generated_room.py):
# Blue Hounds' chest outbound, the bundle, map and veil at Script's 611012, 611014 and 611003.
TRIAL_SEED = 140114
_UC5 = 611026
_MAP = 610019  # Map: Den of the Dead, UC5's vanilla award; unique in each slot's pool
# How long a slot's receipt list must stay silent to count as unchanged (MultiServer.py sends
# nothing for an empty list and only pushes additions).
_QUIET = 2


def _name(row):
    return row["name"]


def _catalog_rows(catalog):
    version = catalog.get("data_version")
    if version != 3:
        raise ValueError(
            f"The trial needs a data version 3 package (apworld/package.py), got {version}"
        )
    items = {row["id"]: row for row in catalog["items"]}
    locations = {row["id"]: row for row in catalog["locations"]}
    for location in GROUND_TARGETS:
        if locations[location]["kind"] != "ground":
            raise ValueError(f"{location} is not a ground placement in this catalog")
    for location in VEIL_CHESTS:
        row = locations[location]
        if row["kind"] != "chest" or items[row["vanilla_item"]]["kind"] != "veil":
            raise ValueError(f"{location} is not a veil chest in this catalog")
    return items, locations


def _check_room(names, placements, slot_data):
    if names != _NAMES:
        raise ValueError(f"The trial needs Vein 1 and Script 2, got {names}")
    for slot, name in names.items():
        if set(placements[slot]) != _LOCATIONS:
            raise ValueError(f"{name} has checks {sorted(placements[slot])}, not the 33")
        if slot_data[slot] != _SLOT_DATA:
            raise ValueError(f"{name} has slot data {slot_data[slot]}, not {_SLOT_DATA}")


def _outbound(placements):
    """Vein's six targets in check order; each must hold an item for Script."""
    vein = placements[_VEIN]
    chest = next((loc for loc in VEIL_CHESTS if vein[loc][1] == _SCRIPT), None)
    if chest is None:
        raise ValueError(f"Neither veil chest {VEIL_CHESTS} holds an item for Script")
    targets = (*GROUND_TARGETS, chest)
    local = [loc for loc in targets if vein[loc][1] != _SCRIPT]
    if local:
        raise ValueError(f"Vein's targets {local} hold items for Vein")
    return [(loc, vein[loc][0]) for loc in sorted(targets)]


def _deliveries(items, placements):
    """Script's lowest location for each incoming type for Vein: a bundle, the map, a veil."""
    incoming = sorted(
        (loc, item) for loc, (item, receiver, _) in placements[_SCRIPT].items() if receiver == _VEIN
    )
    kinds = (
        ("bundle", lambda row: row["kind"] == "consumable" and row["count"] > 1),
        ("map", lambda row: row["id"] == _MAP),
        ("veil", lambda row: row["kind"] == "veil"),
    )
    chosen = []
    for kind, matches in kinds:
        found = next(((loc, item) for loc, item in incoming if matches(items[item])), None)
        if found is None:
            raise ValueError(f"Script holds no {kind} for Vein")
        chosen.append((kind, *found))
    return chosen


def trial(catalog, names, placements, slot_data):
    """The room's trial: Vein's six outbound checks and Script's three deliveries, or ValueError."""
    items, _ = _catalog_rows(catalog)
    _check_room(names, placements, slot_data)
    if any(item == _MAP and to == _VEIN for item, to, _ in placements[_VEIN].values()):
        raise ValueError("Vein's map is in Vein's own world: owning it could mask a UC5 leak")
    return {"outbound": _outbound(placements), "deliveries": _deliveries(items, placements)}


def checkpoint_ledgers(plan):
    """Each slot's (checked locations, receipts as (item, location, finder)) after the six."""
    outbound = plan["outbound"]
    return {
        "Vein": (sorted(loc for loc, _ in outbound), []),
        "Script": ([], [(item, loc, _VEIN) for loc, item in outbound]),
    }


def final_ledgers(plan):
    """Each slot's ledger after Script's three deliveries."""
    checkpoint = checkpoint_ledgers(plan)
    deliveries = plan["deliveries"]
    vein_checked, _ = checkpoint["Vein"]
    _, script_receipts = checkpoint["Script"]
    return {
        "Vein": (vein_checked, [(item, loc, _SCRIPT) for _, loc, item in deliveries]),
        "Script": (sorted(loc for _, loc, _ in deliveries), script_receipts),
    }


def sheet(catalog, plan):
    """The game sheet: what each step must show in the game, as future evidence (not run here).

    The loopback (`rehearse`) proves only the server's side: checks, receipts and their order.
    Whether the game withheld each award, and delivered each receipt, is for the game's own log
    and inventory, attributable to the step's actor.
    """
    items, locations = _catalog_rows(catalog)
    chest = plan["outbound"][-1][0]
    lines = [
        f"Veil chest: {chest} {_name(locations[chest])}",
        "Game evidence (future; the loopback does not prove it). Scripted order, not a route:",
        "Before: a fresh character; Map: Den of the Dead absent; count each article below.",
        "Rule: every item Vein gains comes from its receipts 0-2, none from the six checks.",
    ]
    for step, (loc, item) in enumerate(plan["outbound"], 1):
        row = locations[loc]
        vanilla = items[row["vanilla_item"]]
        level, actor = row["game_key"].split(".")
        lines.append(f"Step {step}: Vein takes {loc} {_name(row)} ({actor} in {level})")
        lines.append(f"  sends item {item} {_name(items[item])} to Script; Vein receives nothing")
        if item == row["vanilla_item"]:
            lines.append(f"  Script's item is the vanilla {_name(vanilla)}: Vein gains none")
        article, count = vanilla["article"], row["vanilla_count"]
        lines.append(f"  inventory: {article} count unchanged (vanilla x{count})")
        if row["kind"] == "ground":
            lines.append(
                f"  log: 'pickups: withheld the game's award of {actor} at tick N' and the "
                f"pickup event for {actor}: gained=0, held=1, persistent=1; a line naming "
                "'a removed trigger' does not identify the actor"
            )
        else:
            lines.append(
                f"  log: 'chests: withheld the game's award of {actor}' and its opened event "
                "with the award withheld and a persistent hold"
            )
        if loc == _UC5:
            lines.append(
                "  Map: Den of the Dead still absent after the pickup, until Vein receipt 1"
            )
    lines.append("Checkpoint: Vein has 6 checked, 0 receipts; Script 6 receipts, indexes 0-5")
    for step, (kind, loc, item) in enumerate(plan["deliveries"], 1):
        row = items[item]
        count, article = row["count"], row["article"]
        lines.append(
            f"Delivery {step} ({kind}): Script checks {loc}; Vein receipt index {step - 1}"
        )
        lines.append(f"  inventory: +{count} {article} ({_name(row)})")
    return lines


def _receipts(client):
    """The slot's whole receipt list from Sync; the server answers nothing for an empty one."""
    client.send("Sync")
    try:
        packet = client.receive("ReceivedItems", timeout=_QUIET)
    except TimeoutError:
        return []
    while packet["index"] != 0:  # a push that was still queued before the answer
        packet = client.receive("ReceivedItems")
    return [(item["item"], item["location"], item["player"]) for item in packet["items"]]


def _quiet(client, name):
    """Nothing new for the slot: no pushed receipt within the quiet time."""
    try:
        packet = client.receive("ReceivedItems", timeout=_QUIET)
    except TimeoutError:
        return
    items, index = packet["items"], packet["index"]
    raise RuntimeError(f"{name} received {items} at index {index}")


def _pushed(client, name, index, expected):
    """The server's next push to the slot: exactly one receipt at `index`."""
    packet = client.receive("ReceivedItems")
    actual = [(item["item"], item["location"], item["player"]) for item in packet["items"]]
    pushed = packet["index"]
    if (pushed, actual) != (index, [expected]):
        raise RuntimeError(f"{name} expected {expected} at {index}, got {actual} at {pushed}")


def ledgers(port):
    """Each slot's (checked locations, receipts) from a fresh tracker connection."""
    result = {}
    for name in _NAMES.values():
        with ap_test_rig.connect_player(port, name, tags=("AP", "Tracker")) as (client, connected):
            result[name] = (sorted(connected["checked_locations"]), _receipts(client))
    return result


def _expect_ledgers(label, port, expected):
    actual = ledgers(port)
    if actual != expected:
        raise RuntimeError(f"{label}: expected ledgers {expected}, got {actual}")
    print(f"{label}: ledgers match {expected}", flush=True)


def play(port, plan):
    """The focused route in its scripted order; each step checked against the oracle."""
    connect = ap_test_rig.connect_player
    with connect(port, "Vein") as (vein, vein_connected):
        with connect(port, "Script") as (script, script_connected):
            for index, (loc, item) in enumerate(plan["outbound"]):
                ap_test_rig.check(vein, vein_connected, loc)
                _pushed(script, "Script", index, (item, loc, _VEIN))
                _quiet(vein, "Vein")
            _expect_ledgers("Checkpoint", port, checkpoint_ledgers(plan))
            for index, (kind, loc, item) in enumerate(plan["deliveries"]):
                ap_test_rig.check(script, script_connected, loc)
                _pushed(vein, "Vein", index, (item, loc, _SCRIPT))
                _quiet(script, "Script")
                print(f"Delivery {index + 1} ({kind}) matched", flush=True)
    _expect_ledgers("Final", port, final_ledgers(plan))


def _prepare(apworld, seed):
    catalog = ap_generated_room.read_catalog(apworld)
    out = Path(tempfile.mkdtemp(prefix=f"trial-{seed}-", dir=_ROOT))
    room = ap_generated_room.generate(apworld, seed, False, out, "v3")
    seed_name, names, placements, slot_data = ap_generated_room.read_room(room)
    plan = trial(catalog, names, placements, slot_data)
    print(f"Room: {room} (seed {seed}, seed name {seed_name})", flush=True)
    for line in sheet(catalog, plan):
        print(line)
    return room, plan


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("command", choices=("plan", "rehearse"))
    parser.add_argument("--apworld", type=Path, required=True, help="a data version 3 package")
    parser.add_argument("--seed", type=int, default=TRIAL_SEED, help="default: %(default)s")
    parser.add_argument("--port", type=int, default=38283, help="the loopback port to serve on")
    args = parser.parse_args()
    _ROOT.mkdir(parents=True, exist_ok=True)
    try:
        room, plan = _prepare(args.apworld, args.seed)
        if args.command == "rehearse":
            # A pristine server: its own run folder and room copy, no saved state.
            run = Path(tempfile.mkdtemp(prefix="trial-run-", dir=_ROOT))
            shutil.copyfile(room, run / room.name)
            with contextlib.ExitStack() as stack:
                stack.enter_context(ap_test_rig.serve_room(args.port, run / room.name, run))
                play(args.port, plan)
            print("Loopback: the focused route matched the oracle (server side only)", flush=True)
    except (ValueError, RuntimeError) as error:
        sys.exit(f"underground_trial: {error}")


if __name__ == "__main__":
    main()
