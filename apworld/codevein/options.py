"""Options for the Underground preview."""

from dataclasses import dataclass

from Options import PerGameCommonOptions
from Options import Toggle

from .catalog import CATALOG


class ExtraPickups(Toggle):
    """Add the Antique Coin between the lockers to the check and item pools."""

    display_name = "Extra Pickups"
    default = int(CATALOG["features"]["extra_pickups"])


@dataclass
class CodeVeinOptions(PerGameCommonOptions):
    extra_pickups: ExtraPickups
