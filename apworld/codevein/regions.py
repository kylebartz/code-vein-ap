"""Build the starting region and its checks."""

from BaseClasses import ItemClassification
from BaseClasses import Region

from .catalog import CATALOG
from .catalog import GOAL
from .items import CodeVeinItem
from .items import OLIVER_DEFEATED
from .locations import CodeVeinLocation
from .locations import OLIVER_EVENT

START_REGION = CATALOG["regions"][0]["name"]


def create_regions(world):
    region = Region(START_REGION, world.player, world.multiworld)
    world.multiworld.regions.append(region)
    for row in world.active_locations():
        region.locations.append(CodeVeinLocation(world.player, row["name"], row["id"], region))

    # Oliver remains a numeric randomized check alongside the local completion event.
    goal_region = world.get_location(GOAL["name"]).parent_region
    event = CodeVeinLocation(world.player, OLIVER_EVENT, None, goal_region)
    goal_region.locations.append(event)
    event.place_locked_item(
        CodeVeinItem(OLIVER_DEFEATED, ItemClassification.progression, None, world.player)
    )
