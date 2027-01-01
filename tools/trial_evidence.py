"""Check a fresh seed 140114 development log and the three inventory readings (#124)."""

import argparse
from dataclasses import dataclass
from dataclasses import field
import json
from pathlib import Path
import re
import shlex
import sys
import zipfile

import ap_generated_room
import underground_trial

# The focused trial's spoiler and ledgers (research/ap-test-rig.md). Vein sends all six
# checks to Script. Only after the checkpoint does Script send these (location, item) pairs.
_LOCATIONS = (*underground_trial.GROUND_TARGETS, 611030)
_DELIVERIES = [(611012, 610005), (611014, 610019), (611003, 610021)]

_LINE = re.compile(r"^\d\d:\d\d:\d\d\.\d{3} +\w+ +mod +(.+)$")
_VERIFIED = re.compile(r"character binding: verified first save slot \d+")
_TRANSITION = re.compile(r"journal (SaveUnloaded|SaveLoaded|NewGame)\b")
_BOUND = "Archipelago: character bound to slot 1, 0 offline checks merged"
_SENT = re.compile(r"Archipelago: sending check (\d+)")
_CONFIRMED = re.compile(r"Archipelago: confirmed check (\d+)")
_GAVE = re.compile(r"Archipelago: gave live item (\d+) from location (\d+)")
_WITHHELD = re.compile(r"(pickups|chests): withheld the game's award of (\S+)(?: at tick (\d+))?")


@dataclass
class Target:
    """One placement's catalog data and the independent records of its award."""

    actor: str
    level: str
    kind: str
    article: str
    count: int
    unique: bool
    item: int
    incoming: int
    withheld: list = field(default_factory=list)
    evidence: list = field(default_factory=list)
    taken: list = field(default_factory=list)
    gains: list = field(default_factory=list)
    sent: bool = False
    confirmed: bool = False


def _targets(catalog):
    if catalog["data_version"] != 3:
        raise ValueError("expected a data version 3 package")
    items = {row["id"]: row for row in catalog["items"]}
    locations = {row["id"]: row for row in catalog["locations"]}
    if len(locations) != 34 or not locations.keys() >= set(_LOCATIONS):
        raise ValueError("expected the 34-location Underground catalog")
    incoming = {item: items[item]["count"] for _, item in _DELIVERIES}
    result = {}
    for location in _LOCATIONS:
        row = locations[location]
        item = items[row["vanilla_item"]]
        if row["kind"] != ("chest" if location == 611030 else "ground"):
            raise ValueError(f"unexpected placement kind for {location}")
        level, actor = row["game_key"].split(".", 1)
        result[location] = Target(
            actor,
            level,
            row["kind"],
            item["article"].rsplit("/", 1)[-1],
            row["vanilla_count"],
            item["unique"],
            item["id"],
            incoming.get(item["id"], 0),
        )
    if not incoming.keys() <= {t.item for t in result.values()}:
        raise ValueError("expected the trial's bundle, map and veil among the original awards")
    return result


def _journal(text, actors, articles, deliveries):
    """Collect the journal's player evidence. A delivery can explain at most one gain."""
    words = shlex.split(text)
    event = words[1]
    fields = dict(word.split("=", 1) for word in words[2:])
    if event == "ItemGained":
        target = articles.get(fields["article"])
        if target:
            count = int(fields["count"])
            if deliveries.get(target.article) == count:
                del deliveries[target.article]
            else:
                target.gains.append(count)
    elif event in ("LocationTaken", "PickupEvidence", "ChestOpened"):
        target = actors.get(fields["actor"])
        if target and target.level == fields["level"]:
            if event == "PickupEvidence":
                target.evidence.append(fields["tick"])
            else:
                target.taken.append((event, fields))


def _collect(text, targets):
    """Verify the run as a whole, retaining individual observations for each verdict."""
    actors = {t.actor: t for t in targets.values()}
    articles = {t.article: t for t in targets.values()}
    # Each delivery shares its article with one of the six original awards.
    awards = {t.item: t for t in targets.values() if t.incoming}
    notes = []
    verified = bound = False
    sent, confirmed, received = [], [], []
    deliveries = {}
    for number, raw in enumerate(text.splitlines(), 1):
        line = _LINE.fullmatch(raw.rstrip())
        if not line:
            continue
        message = line[1]
        if _VERIFIED.fullmatch(message):
            if verified:
                notes.append(f"line {number}: repeated first save")
            verified = True
        elif message.startswith("Archipelago: character bound"):
            if bound or not verified or message != _BOUND:
                notes.append(f"line {number}: expected one fresh Vein binding after the first save")
            bound = True
        elif match := _WITHHELD.fullmatch(message):
            if not bound:
                notes.append(f"line {number}: withheld before binding")
            if match[2] in actors:
                actors[match[2]].withheld.append((match[1], match[3]))
        elif message.startswith("journal "):
            if verified and received != _DELIVERIES and _TRANSITION.match(message):
                notes.append(f"line {number}: character transition interrupted the trial")
                break
            if bound:
                _journal(message, actors, articles, deliveries)
        elif match := _SENT.fullmatch(message):
            location = int(match[1])
            if not bound:
                notes.append(f"line {number}: sent before binding")
            sent.append(location)
            if location in targets:
                if not targets[location].withheld:
                    notes.append(f"line {number}: check {location} sent without a prior withhold")
                targets[location].sent = True
        elif match := _CONFIRMED.fullmatch(message):
            location = int(match[1])
            if location not in sent:
                notes.append(f"line {number}: check confirmed before sending")
            confirmed.append(location)
            if location in targets:
                targets[location].confirmed = True
        elif match := _GAVE.fullmatch(message):
            if sorted(confirmed) != list(_LOCATIONS):
                notes.append(f"line {number}: delivery before all six confirmations")
            item = int(match[1])
            received.append((int(match[2]), item))
            if item in awards:
                target = awards[item]
                deliveries[target.article] = target.incoming
        elif message.startswith(
            (
                "Archipelago: check ",
                "Archipelago: gave ",
                "Archipelago: held ",
                "Archipelago: received ",
                "Archipelago: item ",
                "Archipelago: goal reached",
            )
        ):
            notes.append(f"line {number}: unexpected check, goal or delivery")
    if not bound:
        notes.append("no room binding")
    if sent != list(_LOCATIONS) or sorted(confirmed) != list(_LOCATIONS):
        notes.append("expected six checks sent in trial order, each confirmed once")
    if received != _DELIVERIES:
        notes.append("expected the live bundle, map and veil, once each in trial order")
    return notes


def _inventory_gain(target, inventory):
    """Only matching manual counts can rule out the vanilla award, including a veil."""
    if inventory is None:
        return None, "inventory not recorded"
    counts = [
        inventory.get(key, {}).get(target.article) for key in ("before", "checkpoint", "final")
    ]
    if not all(isinstance(n, int) and not isinstance(n, bool) and n >= 0 for n in counts):
        return None, f"missing or invalid counts for {target.article}"
    before, checkpoint, final = counts
    if target.unique and before:
        return None, "already owned before the pickup"
    changes = (checkpoint - before, final - before - target.incoming)
    if changes == (0, 0):
        return False, "counts match"
    if target.count in changes:
        return True, "counts include the vanilla award"
    return None, "counts disagree with the trial"


def _classify(target, inventory):
    if len(target.taken) != 1:
        return "unknown", "expected one journal entry for the pickup"
    event, fields = target.taken[0]
    if target.kind == "ground":
        held = (
            event == "LocationTaken"
            and fields.get("gained") == "0"
            and fields.get("hold_persistent") == "1"
            and fields.get("hold_tick") == fields["tick"]
            and target.evidence == [fields["tick"]]
            and fields.get("article") == target.article
            and fields.get("count") == str(target.count)
        )
        withheld = (
            len(target.withheld) == 1
            and target.withheld[0][0] == "pickups"
            and target.withheld[0][1] is not None
            and int(target.withheld[0][1]) <= int(fields["tick"])
        )
        gained = fields.get("gained") == "1"
    else:
        held = (
            event == "ChestOpened"
            and fields.get("withheld") == "1"
            and fields.get("contents") == "1"
            and fields.get("article_0") == target.article
            and fields.get("count_0") == str(target.count)
        )
        withheld = target.withheld == [("chests", None)]
        gained = fields.get("withheld") == "0"
    extra, reason = _inventory_gain(target, inventory)
    if gained or target.gains:
        if extra is False:
            return "unknown", "logged gain contradicts the counts"
        extra, reason = True, "logged gain"
    if not (target.sent or target.confirmed) and (extra or withheld):
        return "lost", "no check reported"
    if extra and (target.sent or target.confirmed):
        return "double", reason
    if not target.sent or not target.confirmed:
        return "unknown", "incomplete check"
    if not withheld or not held or fields.get("hold_value") != "1":
        return "unknown", "missing or inconsistent withhold, hold or journal evidence"
    return ("withheld" if extra is False else "unknown"), reason


def validate(text, catalog, inventory=None):
    """Classify the six awards and check binding, checks and grants in capture order."""
    targets = _targets(catalog)
    notes = _collect(text, targets)
    verdicts = {i: _classify(t, inventory) for i, t in targets.items()}
    ok = not notes and all(verdict == "withheld" for verdict, _ in verdicts.values())
    return {"targets": verdicts, "notes": notes, "ok": ok}


def main(argv=None):
    """Exit 1 if any target or the run lacks the evidence needed for a pass."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--inventory", type=Path)
    parser.add_argument("--apworld", type=Path, required=True)
    args = parser.parse_args(argv)
    try:
        catalog = ap_generated_room.read_catalog(args.apworld)
        counts = json.loads(args.inventory.read_text(encoding="utf-8")) if args.inventory else None
        result = validate(args.log.read_text(encoding="utf-8"), catalog, counts)
    except (
        OSError,
        ValueError,
        KeyError,
        IndexError,
        TypeError,
        AttributeError,
        zipfile.BadZipFile,
    ):
        print("Cannot read trial log, inventory or world table", file=sys.stderr)
        return 1
    for location, (verdict, reason) in result["targets"].items():
        print(f"{location} {verdict}: {reason}")
    for note in result["notes"]:
        print(f"note: {note}")
    print("PASS" if result["ok"] else "NOT PASSED")
    return 0 if result["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
