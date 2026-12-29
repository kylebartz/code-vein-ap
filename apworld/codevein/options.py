"""Options for the Underground preview."""

from dataclasses import dataclass

from Options import Choice
from Options import PerGameCommonOptions
from Options import Toggle

from .catalog import CATALOG


class ExtraPickups(Toggle):
    """Add the Antique Coin between the lockers to the check and item pools."""

    display_name = "Extra Pickups"
    default = int(CATALOG["features"]["extra_pickups"])


class OliverSeal(Toggle):
    """Oliver Collins's arena needs his Seal, an item in the pool in place of one Awake MJ018.

    The mod keeps the arena closed until the Seal arrives (#121). Off by default: a partial preview,
    until the arena is proved closed in the game without the Seal after a cold Continue and a loss,
    and on its other paths in.
    """

    display_name = "Oliver Seal"
    default = int(CATALOG["features"]["oliver_seal"])


class Partner(Choice):
    """Whether an AI partner joins you in the field.

    None: the mod sets aside a partner you pick at an Underground Mistle, or bring back after the
    Underground's story, with a notice. Oliver and Louis stay while the story may need them.
    Vanilla: the game's own partner behaviour.
    """

    display_name = "Partner"
    option_none = 0
    option_vanilla = 1
    default = 0


@dataclass
class CodeVeinOptions(PerGameCommonOptions):
    extra_pickups: ExtraPickups
    oliver_seal: OliverSeal
    partner: Partner
