"""Archipelago items and catalog groups."""

from BaseClasses import Item
from BaseClasses import ItemClassification

from .catalog import CATALOG
from .catalog import ITEMS

ITEM_IDS = {row["name"]: item_id for item_id, row in ITEMS.items()}
ITEM_GROUPS = {
    group_name: {row["name"] for row in ITEMS.values() if row["group"] == group}
    for group, group_name in CATALOG["groups"].items()
}
PROGRESSION_IDS = {int(key) for row in CATALOG["locations"] for key in row["requires"]}
OLIVER_DEFEATED = "Oliver Defeated"


class CodeVeinItem(Item):
    game = "Code Vein"


def create_item(name, player):
    item_id = ITEM_IDS[name]
    if item_id in PROGRESSION_IDS:
        classification = ItemClassification.progression
    elif ITEMS[item_id]["kind"] == "weapon":
        classification = ItemClassification.useful
    else:
        classification = ItemClassification.filler
    return CodeVeinItem(name, classification, item_id, player)
