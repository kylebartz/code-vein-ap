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

    def features(self):
        """The packaged boolean features, as slot data gives them."""
        return {
            "extra_pickups": bool(self.options.extra_pickups.value),
            "oliver_seal": bool(self.options.oliver_seal.value),
        }

    def active_locations(self):
        features = self.features()
        return (
            row for row in LOCATIONS.values() if row["feature"] is None or features[row["feature"]]
        )

    def create_regions(self):
        regions.create_regions(self)

    def create_items(self):
        # One receipt per active check; each enabled feature item, such as the Seal, takes the
        # place of one filler receipt, so the pool stays as large as the checks (data/README.md).
        names = [ITEMS[row["vanilla_item"]]["name"] for row in self.active_locations()]
        features = self.features()
        for row in ITEMS.values():
            if row["feature"] is not None and features[row["feature"]]:
                names.remove(self.get_filler_item_name())
                names.append(row["name"])
        self.multiworld.itempool.extend(self.create_item(name) for name in names)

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
            "features": self.features(),
            "partner": self.options.partner.current_key,
        }
