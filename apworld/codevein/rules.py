"""Apply catalog receipt-count requirements and preview completion."""

from worlds.generic.Rules import set_rule

from .catalog import GOAL
from .catalog import ITEMS
from .items import OLIVER_DEFEATED
from .locations import OLIVER_EVENT


def _access_rule(row, features, player):
    # A requirement on an item whose feature is off is dropped: that item is not in the game.
    requirements = {
        ITEMS[int(item_id)]["name"]: count
        for item_id, count in row["requires"].items()
        if ITEMS[int(item_id)]["feature"] is None or features[ITEMS[int(item_id)]["feature"]]
    }
    return lambda state: state.has_all_counts(requirements, player)


def set_rules(world):
    features = world.features()
    for row in world.active_locations():
        set_rule(world.get_location(row["name"]), _access_rule(row, features, world.player))

    set_rule(world.get_location(OLIVER_EVENT), world.get_location(GOAL["name"]).access_rule)
    world.multiworld.completion_condition[world.player] = lambda state: state.has(
        OLIVER_DEFEATED, world.player
    )
