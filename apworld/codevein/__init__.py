"""Code Vein Underground preview world for Archipelago."""

from BaseClasses import Tutorial
from worlds.AutoWorld import WebWorld
from worlds.AutoWorld import World

from . import items
from . import regions
from . import rules
from .catalog import CATALOG
from .catalog import GOAL
from .catalog import ITEMS
from .catalog import LOCATIONS
from .locations import LOCATION_GROUPS
from .locations import LOCATION_IDS
from .options import CodeVeinOptions


class CodeVeinWebWorld(WebWorld):
    theme = "stone"
    tutorials = [
        Tutorial(
            "Underground Preview Setup",
            "Install the Code Vein world and generate an Underground seed.",
            "English",
            "setup_en.md",
            "setup/en",
            ["Code Vein Archipelago contributors"],
        )
    ]


class CodeVeinWorld(World):
    """Randomize the Underground preview and defeat Oliver Collins."""

    game = "Code Vein"
    web = CodeVeinWebWorld()
    options_dataclass = CodeVeinOptions
    options: CodeVeinOptions
    origin_region_name = regions.START_REGION

    item_name_to_id = items.ITEM_IDS
    item_name_groups = items.ITEM_GROUPS
    location_name_to_id = LOCATION_IDS
    location_name_groups = LOCATION_GROUPS

    def _features(self):
        return {"extra_pickups": bool(self.options.extra_pickups.value)}

    def active_locations(self):
        features = self._features()
        return (
            row for row in LOCATIONS.values() if row["feature"] is None or features[row["feature"]]
        )

    def create_regions(self):
        regions.create_regions(self)

    def create_items(self):
        self.multiworld.itempool.extend(
            self.create_item(ITEMS[row["vanilla_item"]]["name"]) for row in self.active_locations()
        )

    def create_item(self, name):
        return items.create_item(name, self.player)

    def get_filler_item_name(self):
        return "Awake MJ018"

    def set_rules(self):
        rules.set_rules(self)

    def fill_slot_data(self):
        return {
            "slot_data_version": 1,
            "data_version": CATALOG["data_version"],
            "goal": GOAL["key"],
            "features": self._features(),
            "partner": self.options.partner.current_key,
        }
