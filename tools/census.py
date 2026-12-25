"""Count the game's locations and articles and test which key identifies each (issue #72).

    python -E -s tools/census.py [--census <folder>] [--manual <locations.json>]
                                 [--guide <tsv>] [-o <folder>]

Reads what the census extractor (`tools/census/`, `task census-extract`) wrote under
local/census/ (actors.jsonl, articles.jsonl, tables.jsonl), the Archipelago Manual's
locations.json and a guide's per-area list (a TSV: area, item, separate pickups, ground or
chest), all kept under local/census/ (never committed). Writes local/census/report.md and the
TSVs beside it (placements, articles, collisions, mismatches), and prints the report's summary.
Checked on Steam 1.53.93354.

A placement is a placed actor of the extract: a ground item (`FieldTriggerItemBase` with an
article), a chest (`ItemChestBase`), a boss area (`BossAreaBase`) or a Mistle
(`CheckPointBase`). Its area comes from its map's name (`St02_…` is Ruined City Underground,
`PDFixed09_…` the Depths: Den of the Dead). Its candidate keys are tested for uniqueness across
the whole game, and the community's locations are matched to the placements per area by vanilla
item and kind.
"""

import argparse
from collections import Counter
from collections import defaultdict
from collections.abc import Callable, Iterable
from dataclasses import dataclass
from dataclasses import field
import difflib
import json
from pathlib import Path
import re
import sys
from typing import TypeVar

if sys.version_info < (3, 11):
    sys.exit("needs Python 3.11 or newer")

REPO = Path(__file__).resolve().parent.parent
DEFAULT_CENSUS = REPO / "local/census"

T = TypeVar("T")

# A map's area, from the first part of its file name. The main areas were named by the items they
# share with the Manual's regions (each folder's best match by far); the Depths by their keys and
# vestige parts, and the three DLC Depths by their Core Fragments (Fextralife's Depths pages).
AREAS = {
    "Base01": "Home Base",
    "Base02": "Home Base",
    "St01": "Provisional Government Outskirts",
    "St02": "Ruined City Underground",
    "St04": "Dried-Up Trenches",
    "St05": "Ruined City Center",
    "St06": "Howling Pit",
    "St07": "Cathedral Of Sacred Blood",
    "St09": "Ridge Of Frozen Souls",
    "St10": "Ashen Cavern",
    "St11": "City Of Falling Flame",
    "St12": "Crown Of Sand",
    "St13": "Crypt Spire",
    "St14": "Provisional Government Center",
    "St15": "Gaol Of The Stagnant Blood",
    "St17": "Memories Of Player",
    "St18": "Tutorial",
    "St19": "Training",
    "St21": "Tower Of Trials I",
    "St22": "Tower Of Trials II",
    "St23": "Tower Of Trials III",
    "PDFixed09": "Depths: Den Of The Dead",
    "PDFixed10": "Depths: Den Of Darkness",
    "PDFixed11": "Depths: Town Of Sacrifice",
    "PDFixed12": "Depths: Eternal Abyss",
    "PDFixed13": "Depths: Swirling Flood",
    "PDFixed14": "Depths: Flood Of Impurity",
    "PDFixed15": "Depths: Fiery Oblivion",
    "PDFixed16": "Depths: Cliffs Of Rust",
    "PDFixed17": "Depths: Silent White",
    "PDFixed18": "Depths: Celestial Ice Prison",
    "PDFixed20": "Depths: Arachnid Grotto",
    "PDFixed22": "Depths: Misty Ruins",
    "PDFixed23": "Depths: Rocky Ruins",
    "PDFixed24": "Depths: Zero District",
    "PDFixed25": "Depths: Void District",
}

# The Manual's categories that aren't areas.
MANUAL_OTHER = {"Quests", "Starting Locations"}

VESTIGE_FOLDER = "/Items/Category/BloodCrystal/"

# The placements that hold an item, and the community's kinds they are matched with.
ITEM_KINDS = ("ground", "vestige", "chest", "drop")
COMMUNITY_ITEM_KINDS = ("ground", "chest", "drop")


@dataclass
class Placement:
    """A placed actor that holds or gives something, with its candidate keys."""

    area: str
    kind: str  # ground, vestige, chest, boss, miniboss, mistle
    level: str  # the map's package name, e.g. St02_Underpass_GameBP
    actor: str
    actor_class: str
    articles: list[tuple[str, int]] = field(default_factory=list)  # (asset, count)
    hold_state_name: str = ""
    arrived_flag: str = ""
    defeat_symbol: str = ""
    once_symbols: list[str] = field(default_factory=list)
    location: list[float] | None = None

    @property
    def actor_path(self) -> str:
        """The level and actor names, the form a Mistle's ARRIVED_FLAG takes."""
        return f"{self.level}.{self.actor}"


@dataclass
class Article:
    """An article asset: one item, weapon, veil, Blood Code or gift."""

    asset: str  # its package path, without .uasset
    object_name: str
    article_class: str
    name: str
    article_id: str
    flag_symbol: str
    uses_flag: bool


@dataclass
class Community:
    """A location from the community's lists."""

    source: str
    area: str
    kind: str  # ground, chest, drop, boss, other
    item: str
    label: str


class InputError(ValueError):
    """An input file that isn't what the tool expects; main turns it into its message."""


def read_lines(path: Path) -> Iterable[tuple[str, dict]]:
    """The records of a JSON-lines file, each with its place (`file:line`) for an error."""
    for number, line in enumerate(read_text(path).splitlines(), 1):
        if not line.strip():
            continue
        try:
            yield f"{path}:{number}", json.loads(line)
        except json.JSONDecodeError as error:
            raise InputError(f"{path}:{number}: not JSON ({error})") from error


def read_text(path: Path) -> str:
    """A text file, or an InputError if it isn't UTF-8."""
    try:
        return path.read_text(encoding="utf-8")
    except UnicodeDecodeError as error:
        raise InputError(f"{path}: not UTF-8 ({error})") from error


def parsed(place: str, parse: Callable[[dict], T], record: dict) -> T:
    """One record parsed, or an InputError that names its place and the missing field."""
    try:
        return parse(record)
    except (KeyError, TypeError, ValueError, AttributeError) as error:
        raise InputError(f"{place}: a record this tool can't read ({error!r})") from error


def object_path(reference: dict | None) -> str:
    """The package of an object reference: `…/DA_X.0` is `…/DA_X`."""
    if not reference:
        return ""
    return reference.get("ObjectPath", "").rsplit(".", 1)[0]


def area_of(map_path: str) -> str:
    """The area of a map, from its file name's first part, or "" if it is in none."""
    stem = Path(map_path).stem
    prefix = stem.split("_", 1)[0]
    return AREAS.get(prefix, "")


def kind_of(classes: list[str], properties: dict, own: set[str]) -> str:
    """The placement's kind, or "" for an actor that is no location (a chair, a message).

    A ground item's article is one its level sets (own, the properties the placement stores):
    BP_FieldTriggerItemBase's default ItemArticle (DA_ItemHeal, Regeneration) is a placeholder
    that the chairs, messages and event triggers made from it inherit, and every placed item
    sets its own.
    """
    if "BossAreaBase" in classes:
        symbol = properties.get("BossDefeatSymbol", "")
        return "miniboss" if "_Sub" in symbol or properties.get("bNotGoal") else "boss"
    if "ItemChestBase" in classes:
        return "chest"
    if "CheckPointBase" in classes:
        return "mistle"
    if "FieldTriggerItemBase" in classes and "FTLostExp" not in classes:
        article = object_path(properties.get("ItemArticle")) if "ItemArticle" in own else ""
        if not article:
            return ""
        return "vestige" if VESTIGE_FOLDER in article + "/" else "ground"
    return ""


def articles_of(properties: dict) -> list[tuple[str, int]]:
    """The articles an actor holds or gives, with their counts."""
    found = []
    if properties.get("ItemArticle"):
        found.append((object_path(properties["ItemArticle"]), int(properties.get("ItemCount", 1))))
    for info in properties.get("SpawnItemInfos", []):
        found.append((object_path(info.get("ItemArticle")), int(info.get("ItemCount", 1))))
    for reward in properties.get("BossAreaRewards", []):
        found.append((object_path(reward.get("ItemArticle")), int(reward.get("ItemCount", 1))))
    return [(asset, count) for asset, count in found if asset]


def drops_once(record: dict) -> list[dict]:
    """The entries of an enemy's drop list that it drops once, behind their DropProgressSymbol.

    The rest of a list is a weighted pool (each pool's weights sum to 100, one entry often
    nothing). Each of these is the only entry of its pool, at weight 100.
    """
    return [d for d in record.get("drops", []) if d.get("DropProgressSymbol")]


def placement_of(record: dict) -> Placement | None:
    """The placement an extracted actor is, or None if it is no location."""
    properties = record["properties"]
    kind = kind_of(record["classes"], properties, set(record["own_properties"]))
    once = drops_once(record)
    if not kind and once:
        kind = "drop"
    if not kind:
        return None
    rewards = properties.get("BossAreaRewards", [])
    symbols = [r["SymbolForGainOnlyOnce"] for r in rewards if r.get("SymbolForGainOnlyOnce")]
    articles = articles_of(properties)
    if kind == "drop":
        symbols = [d["DropProgressSymbol"] for d in once]
        articles = [(object_path(d["ItemArticle"]), int(d.get("ItemCount", 1))) for d in once]
    return Placement(
        area=area_of(record["map"]),
        kind=kind,
        level=Path(record["map"]).stem,
        actor=record["actor"],
        actor_class=record["classes"][0] if record["classes"] else "",
        articles=articles,
        hold_state_name=properties.get("HoldStateFlagName", ""),
        arrived_flag=properties.get("ARRIVED_FLAG", ""),
        defeat_symbol=properties.get("BossDefeatSymbol", ""),
        once_symbols=symbols,
        location=record.get("location"),
    )


def article_of(record: dict) -> Article:
    """An extracted article."""
    properties = record["properties"]
    return Article(
        asset=record["asset"].removesuffix(".uasset"),
        object_name=record["object"],
        article_class=record["classes"][0] if record["classes"] else "",
        name=record.get("name") or "",
        article_id=properties.get("ArticleID", ""),
        flag_symbol=properties.get("ArticleFlagSymbol", ""),
        uses_flag=bool(properties.get("bIsUseArticleFlag", False)),
    )


def normalize(name: str) -> str:
    """An item name compared across sources: letters and digits, lower case, no "+3".

    The Manual's "Depths X Map" is "Map: X", and its "RV Master 101" "Rv Mastery (101)".
    """
    name = re.sub(r"\s*\+\d+$", "", name.strip())
    name = re.sub(r"^Depths? (.*) Map$", r"Map \1", name)
    name = re.sub(r"^RV Master(?:y)? \(?(\d+)\)?$", r"RV Mastery \1", name, flags=re.I)
    return re.sub(r"[^a-z0-9]", "", name.lower())


def names_of(item: str) -> list[str]:
    """The names an item may go by: as written, and without a trailing count.

    "Chemical Light 2" is the Manual's second Chemical Light.
    """
    names = [normalize(item)]
    bare = re.sub(r"\s+\d+$", "", item)
    if bare != item:
        names.append(normalize(bare))
    return names


def similar(written: str, placed: str) -> bool:
    """Whether a name written by a guide may be a placement's despite a typo or a suffix.

    A Depths weapon is named with its degeneration ("Heavy Axe Fortification").
    """
    if len(placed) >= 5 and written.startswith(placed):
        return True
    return difflib.SequenceMatcher(None, written, placed).ratio() >= 0.88


def area_key(area: str) -> str:
    """An area name compared across sources: "Depths Zero District" is "Depths: Zero District"."""
    return re.sub(r"[^a-z0-9]", "", area.lower())


# The vanilla item in parentheses at the end; three names close it with "_" or ")_" instead.
MANUAL_ITEM = re.compile(r"\(([^()]*?)\)?_?\s*$")
# A Depths key drop the Manual names without parentheses: "Depths: COR South Path Cliffs Of Rust
# Key 2 Enemy Drop" (the key's name, up to three words and "Key N", before "Enemy Drop").
MANUAL_KEY_DROP = re.compile(r"((?:\S+ ){1,3}Key \d+) Enemy Drop$")
# A chest unless the chest is only a landmark: "RCU, Item In 1st Chest (…)" and "DUT, Caverns
# Cliffs Chest (…)" are chests, "RCU, Item At Dead End By 1st Chest (…)" is not.
CHEST_LANDMARK = re.compile(r"\b(?:By|Near|Before|Below|Behind|Beside|After|Under)\b[^,]*\bChest\b")


def is_chest(name: str) -> bool:
    """Whether a Manual location is a chest."""
    return bool(re.search(r"\bChest\b", name)) and not CHEST_LANDMARK.search(name)


def manual_location(record: dict) -> Community:
    """A location of the Manual: its area, kind and vanilla item, from its name."""
    name = record["name"]
    category = (record.get("category") or [""])[0]
    area = record.get("region", "") if category in MANUAL_OTHER else category
    match = MANUAL_ITEM.search(name)
    if category in MANUAL_OTHER:
        kind = "other"
    elif name.startswith("Beat "):
        kind = "boss"
    elif re.search(r"\bDrop\b| Gives ", name):
        kind = "drop" if "Drop" in name else "other"
    elif not match and "Vestige" not in name:
        kind = "other"
    else:
        kind = "chest" if is_chest(name) else "ground"
    key_drop = MANUAL_KEY_DROP.search(name)
    if match:
        item = match.group(1)
    elif key_drop:
        item = key_drop.group(1)
    elif kind == "boss":
        item = name.removeprefix("Beat ")
    else:
        item = name.split(", ", 1)[-1]
    return Community("manual", area, kind, item, name)


def read_manual(path: Path) -> list[Community]:
    """The Manual's locations.json."""
    try:
        records = json.loads(read_text(path))
    except json.JSONDecodeError as error:
        raise InputError(f"{path}: not JSON ({error})") from error
    if not isinstance(records, list):
        raise InputError(f"{path}: expected a list of locations")
    return [parsed(f"{path}: location {n}", manual_location, r) for n, r in enumerate(records, 1)]


def read_guide(path: Path) -> list[Community]:
    """A guide's per-area list: one location for each separate pickup."""
    found = []
    for number, line in enumerate(read_text(path).splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        fields = line.split("\t")
        if len(fields) != 4 or not fields[2].isdigit():
            raise InputError(f"{path}:{number}: expected area, item, count, container (tabs)")
        area, item, count, container = fields
        for _ in range(int(count)):
            found.append(Community("guide", area, container, item, f"{area}: {item}"))
    return found


@dataclass
class Census:
    """Everything read, indexed."""

    placements: list[Placement]
    articles: dict[str, Article]
    tables: list[dict]
    skipped: Counter

    def name_of(self, asset: str) -> str:
        """An article's English name, or its asset's name if the extract has no such article."""
        article = self.articles.get(asset)
        return article.name if article and article.name else Path(asset).name


def read_census(folder: Path) -> Census:
    """The extract in a folder."""
    placements, skipped = [], Counter()
    for place, record in read_lines(folder / "actors.jsonl"):
        placement = parsed(place, placement_of, record)
        if placement is None:
            skipped[record["classes"][0] if record["classes"] else "?"] += 1
        else:
            placements.append(placement)
    articles = {}
    for place, record in read_lines(folder / "articles.jsonl"):
        article = parsed(place, article_of, record)
        articles[article.asset] = article
    tables = [parsed(place, table_of, r) for place, r in read_lines(folder / "tables.jsonl")]
    return Census(placements, articles, tables, skipped)


def table_of(record: dict) -> dict:
    """An extracted data table: its row type and rows."""
    if not isinstance(record["rows"], dict):
        raise TypeError("rows is no object")
    return {
        "asset": record["asset"],
        "row_struct": str(record["row_struct"]),
        "rows": record["rows"],
    }


def collisions(values: Iterable[tuple[str, str]]) -> dict[str, list[str]]:
    """The values given by more than one owner: value -> owners, for (value, owner) pairs."""
    owners = defaultdict(list)
    for value, owner in values:
        if value:
            owners[value].append(owner)
    return {value: names for value, names in sorted(owners.items()) if len(names) > 1}


def duplicates(census: Census, reach: float = 100.0) -> list[tuple[str, str, str]]:
    """Placements of one article at one spot in two maps (a level's variants).

    Each is (item, first actor path, second), the spots within `reach` units.
    """
    found, seen = [], defaultdict(list)
    for p in census.placements:
        if p.articles and p.location and p.kind in ITEM_KINDS:
            seen[(p.area, p.articles[0][0])].append(p)
    for (_, asset), group in seen.items():
        for i, first in enumerate(group):
            for second in group[i + 1 :]:
                apart = sum((x - y) ** 2 for x, y in zip(first.location, second.location)) ** 0.5
                if first.level != second.level and apart <= reach:
                    found.append((census.name_of(asset), first.actor_path, second.actor_path))
    return found


def key_collisions(census: Census) -> dict[str, dict[str, list[str]]]:
    """Every candidate key's collisions, by key name."""
    placed = census.placements
    items = [p for p in placed if p.kind in ITEM_KINDS]
    articles = census.articles.values()
    return {
        "actor path (level.actor)": collisions((p.actor_path, p.area) for p in placed),
        "actor name alone": collisions((p.actor, p.level) for p in placed),
        "HoldStateFlagName": collisions((p.hold_state_name, p.actor_path) for p in placed),
        "Mistle ARRIVED_FLAG": collisions((p.arrived_flag, p.actor_path) for p in placed),
        "boss BossDefeatSymbol": collisions((p.defeat_symbol, p.actor_path) for p in placed),
        "drop DropProgressSymbol": collisions(
            (s, p.actor_path) for p in placed if p.kind == "drop" for s in p.once_symbols
        ),
        "vanilla article's ArticleFlagSymbol": collisions(
            (census.articles[a].flag_symbol, p.actor_path)
            for p in items
            for a, _ in p.articles[:1]
            if a in census.articles
        ),
        "article ArticleID": collisions((a.article_id, a.asset) for a in articles),
        "article object name": collisions((a.object_name, a.asset) for a in articles),
        "article ArticleFlagSymbol": collisions(
            (a.flag_symbol, a.asset) for a in articles if a.uses_flag
        ),
        "article English name": collisions((a.name, a.asset) for a in articles),
    }


@dataclass
class Match:
    """The community's locations against the placements of one area."""

    area: str
    matched: int = 0
    kind_differs: list[str] = field(default_factory=list)
    name_differs: list[str] = field(default_factory=list)
    only_community: list[str] = field(default_factory=list)
    only_files: list[str] = field(default_factory=list)
    bosses: tuple[int, int] = (0, 0)  # (community, files)


def file_items(census: Census, area: str) -> list[tuple[str, str, str]]:
    """The (item, kind, actor path) of an area's ground items and chests: a chest's first item."""
    found = []
    for p in census.placements:
        if area_key(p.area) == area and p.kind in ITEM_KINDS and p.articles:
            kind = p.kind if p.kind in ("chest", "drop") else "ground"
            found.append((normalize(census.name_of(p.articles[0][0])), kind, p.actor_path))
    return found


# The passes of a match, strictest first: the same name and kind, the same name, a similar name.
PASSES = (
    lambda names, name, same_kind: name in names and same_kind,
    lambda names, name, same_kind: name in names,
    lambda names, name, same_kind: any(similar(n, name) for n in names),
)


def match_area(census: Census, area: str, community: list[Community]) -> Match:
    """Matches an area's community item locations to its placements, pass by pass."""
    result = Match(area)
    free = file_items(census, area_key(area))
    wanted = [c for c in community if c.kind in COMMUNITY_ITEM_KINDS]
    for number, accepts in enumerate(PASSES):
        left = []
        for location in wanted:
            names = names_of(location.item)
            index = next(
                (
                    i
                    for i, (name, kind, _) in enumerate(free)
                    if accepts(names, name, kind == location.kind)
                ),
                None,
            )
            if index is None:
                left.append(location)
                continue
            name, kind, path = free.pop(index)
            result.matched += 1
            if kind != location.kind:
                result.kind_differs.append(f"{location.label} ({location.kind}) ~ {path} ({kind})")
            if number == 2:
                result.name_differs.append(f"{location.label} ~ {path}: {name}")
        wanted = left
    result.only_community = [f"{c.label} [{c.kind}]" for c in wanted]
    result.only_files = [f"{path} [{kind}]: {name}" for name, kind, path in free]
    bosses = sum(1 for c in community if c.kind == "boss")
    placed = sum(
        1
        for p in census.placements
        if area_key(p.area) == area_key(area) and p.kind in ("boss", "miniboss")
    )
    result.bosses = (bosses, placed)
    return result


def match_all(census: Census, community: list[Community]) -> list[Match]:
    """Every area's match, in the order of AREAS."""
    by_area = defaultdict(list)
    for location in community:
        by_area[area_key(location.area)].append(location)
    areas = dict.fromkeys(area_key(a) for a in AREAS.values())
    areas.update(dict.fromkeys(by_area))
    names = {area_key(c.area): c.area for c in community}
    names.update({area_key(a): a for a in AREAS.values()})
    return [match_area(census, names[a], by_area.get(a, [])) for a in areas]


def counts(census: Census) -> dict[str, Counter]:
    """Placements per area and kind."""
    table = defaultdict(Counter)
    for p in census.placements:
        table[p.area or "(no area)"][p.kind] += 1
    return table


KINDS = ("ground", "vestige", "chest", "drop", "boss", "miniboss", "mistle")


def counts_table(census: Census) -> list[str]:
    """The Markdown table of placements per area and kind."""
    table = counts(census)
    lines = ["| Area | " + " | ".join(KINDS) + " | all |", "|---" * (len(KINDS) + 2) + "|"]
    total = Counter()
    for area in sorted(table, key=lambda a: (a.startswith("Depths"), a)):
        row = table[area]
        total.update(row)
        cells = " | ".join(str(row[k]) for k in KINDS)
        lines.append(f"| {area} | {cells} | {sum(row.values())} |")
    cells = " | ".join(str(total[k]) for k in KINDS)
    lines.append(f"| **all** | {cells} | {sum(total.values())} |")
    return lines


def collision_lines(found: dict[str, dict[str, list[str]]], census: Census) -> list[str]:
    """The Markdown summary of the candidate keys."""
    set_names = sum(1 for p in census.placements if p.hold_state_name)
    lines = [
        "| Key | colliding values | owners in collisions |",
        "|---|---|---|",
    ]
    for key, values in found.items():
        owners = sum(len(v) for v in values.values())
        lines.append(f"| {key} | {len(values)} | {owners} |")
    lines.append("")
    lines.append(
        f"Placements with a HoldStateFlagName set: {set_names} of {len(census.placements)}."
    )
    arrived = [p for p in census.placements if p.kind == "mistle"]
    named = sum(1 for p in arrived if p.arrived_flag)
    same = sum(1 for p in arrived if p.arrived_flag == p.actor_path)
    lines.append(
        f"Mistles: {len(arrived)}, {named} with an ARRIVED_FLAG, {same} of them equal to the "
        "actor path."
    )
    return lines


def match_lines(matches: list[Match], community: list[Community]) -> list[str]:
    """The Markdown table of the match per area."""
    wanted = Counter(area_key(c.area) for c in community if c.kind in COMMUNITY_ITEM_KINDS)
    lines = [
        "| Area | community items | matched | kind differs | name differs | only community | "
        "only files | bosses (community, files) |",
        "|---|---|---|---|---|---|---|---|",
    ]
    for m in matches:
        lines.append(
            f"| {m.area} | {wanted[area_key(m.area)]} | {m.matched} | {len(m.kind_differs)} | "
            f"{len(m.name_differs)} | {len(m.only_community)} | {len(m.only_files)} | "
            f"{m.bosses[0]}, {m.bosses[1]} |"
        )
    return lines


def write_tsv(path: Path, header: list[str], rows: Iterable[list]) -> None:
    """Writes a TSV with a header."""
    with path.open("w", encoding="utf-8", newline="\n") as out:
        out.write("\t".join(header) + "\n")
        for row in rows:
            out.write("\t".join(str(v) for v in row) + "\n")


def write_tables(out: Path, census: Census, found: dict, matches: dict[str, list[Match]]) -> None:
    """Writes the TSVs beside the report."""
    write_tsv(
        out / "placements.tsv",
        [
            "area",
            "kind",
            "level",
            "actor",
            "class",
            "articles",
            "hold state name",
            "arrived flag",
            "defeat symbol",
            "location",
        ],
        (
            [
                p.area,
                p.kind,
                p.level,
                p.actor,
                p.actor_class,
                "; ".join(f"{census.name_of(a)} x{n}" for a, n in p.articles),
                p.hold_state_name,
                p.arrived_flag,
                p.defeat_symbol,
                p.location,
            ]
            for p in census.placements
        ),
    )
    write_tsv(
        out / "articles.tsv",
        ["asset", "object", "class", "name", "ArticleID", "ArticleFlagSymbol", "uses flag"],
        (
            [
                a.asset,
                a.object_name,
                a.article_class,
                a.name,
                a.article_id,
                a.flag_symbol,
                a.uses_flag,
            ]
            for a in census.articles.values()
        ),
    )
    write_tsv(
        out / "collisions.tsv",
        ["key", "value", "owners"],
        (
            [key, value, "; ".join(owners)]
            for key, values in found.items()
            for value, owners in values.items()
        ),
    )
    write_tsv(
        out / "mismatches.tsv",
        ["source", "area", "side", "what"],
        (
            [source, m.area, side, what]
            for source, results in matches.items()
            for m in results
            for side, entries in (
                ("kind differs", m.kind_differs),
                ("name differs", m.name_differs),
                ("only community", m.only_community),
                ("only files", m.only_files),
            )
            for what in entries
        ),
    )


def table_lines(census: Census) -> list[str]:
    """The Markdown summary of the data tables that name an article, by row type."""
    rows, assets = Counter(), Counter()
    for table in census.tables:
        rows[table["row_struct"]] += len(table["rows"])
        assets[table["row_struct"]] += 1
    lines = ["| Row type | tables | rows |", "|---|---|---|"]
    lines += [f"| {kind} | {assets[kind]} | {count} |" for kind, count in sorted(rows.items())]
    return lines


def report(
    census: Census,
    found: dict,
    matches: dict[str, list[Match]],
    community: dict[str, list[Community]],
) -> list[str]:
    """The report's Markdown."""
    lines = ["# Census", "", "## Placements per area and kind", ""]
    lines += counts_table(census)
    lines += [
        "",
        "Actors left out (no article: chairs, messages):",
        f"{sum(census.skipped.values())} in {len(census.skipped)} classes.",
        "",
    ]
    lines += ["## Candidate keys", ""] + collision_lines(found, census)
    twins = duplicates(census)
    lines += ["", f"One article at one spot in two maps: {len(twins)}."]
    lines += [f"*   {item}: {a} and {b}" for item, a, b in twins]
    by_class = Counter(a.article_class for a in census.articles.values())
    lines += ["", f"Articles: {len(census.articles)} ({dict(sorted(by_class.items()))}).", ""]
    lines += ["## Tables that name an article", ""] + table_lines(census) + [""]
    for source, results in matches.items():
        lines += [f"## Match: {source}", ""] + match_lines(results, community[source]) + [""]
        other = Counter(c.kind for c in community[source] if c.kind not in COMMUNITY_ITEM_KINDS)
        lines += [f"Not matched by item: {dict(sorted(other.items()))}.", ""]
    return lines


def main(argv: list[str] | None = None) -> int | str:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n", maxsplit=1)[0])
    parser.add_argument(
        "--census",
        type=Path,
        default=DEFAULT_CENSUS,
        help="the extract's folder (default local/census)",
    )
    parser.add_argument(
        "--manual", type=Path, help="the Manual's locations.json (default <census>/community/)"
    )
    parser.add_argument(
        "--guide", type=Path, help="a guide's TSV (default <census>/community/fextralife.tsv)"
    )
    parser.add_argument("-o", "--out", type=Path, help="output folder (default <census>)")
    args = parser.parse_args(argv)
    manual = args.manual or args.census / "community/locations.json"
    guide = args.guide or args.census / "community/fextralife.tsv"
    out = args.out or args.census
    extract = [args.census / f"{name}.jsonl" for name in ("actors", "articles", "tables")]
    for path in (*extract, manual, guide):
        if not path.is_file():
            return f"no {path} (task census-extract, and the community lists: tools/README.md)"

    try:
        census = read_census(args.census)
        community = {"Manual": read_manual(manual), "guide": read_guide(guide)}
    except InputError as error:
        return str(error)
    found = key_collisions(census)
    matches = {source: match_all(census, places) for source, places in community.items()}

    out.mkdir(parents=True, exist_ok=True)
    write_tables(out, census, found, matches)
    text = report(census, found, matches, community)
    (out / "report.md").write_text("\n".join(text) + "\n", encoding="utf-8")
    print("\n".join(text))
    return 0


if __name__ == "__main__":
    sys.exit(main())
