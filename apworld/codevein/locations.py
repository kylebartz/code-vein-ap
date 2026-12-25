"""Archipelago checks and catalog groups."""

from BaseClasses import Location

from .catalog import CATALOG
from .catalog import LOCATIONS

LOCATION_IDS = {row["name"]: location_id for location_id, row in LOCATIONS.items()}
LOCATION_GROUPS = {
    group: {LOCATIONS[location_id]["name"] for location_id in ids}
    for group, ids in CATALOG["location_groups"].items()
}
OLIVER_EVENT = "Defeat Oliver Collins"


class CodeVeinLocation(Location):
    game = "Code Vein"
