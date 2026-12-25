"""Apply catalog receipt-count requirements and preview completion."""

from worlds.generic.Rules import set_rule

from .catalog import GOAL
from .catalog import ITEMS
from .items import OLIVER_DEFEATED
from .locations import OLIVER_EVENT


def _access_rule(row, player):
    requirements = {
        ITEMS[int(item_id)]["name"]: count for item_id, count in row["requires"].items()
    }
    return lambda state: state.has_all_counts(requirements, player)


def set_rules(world):
    for row in world.active_locations():
        set_rule(world.get_location(row["name"]), _access_rule(row, world.player))

    set_rule(world.get_location(OLIVER_EVENT), world.get_location(GOAL["name"]).access_rule)
    world.multiworld.completion_condition[world.player] = lambda state: state.has(
        OLIVER_DEFEATED, world.player
    )
