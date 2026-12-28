# Code Vein Underground preview

Install [Archipelago 0.6.8](https://github.com/ArchipelagoMW/Archipelago/releases/tag/0.6.8) or
[0.6.7](https://github.com/ArchipelagoMW/Archipelago/releases/tag/0.6.7).
Open `codevein.apworld` with the Archipelago Launcher to install it. Put the supplied
`CodeVein.yaml` in the generator's player YAML directory and run Generate. To include multiple
players, give each YAML its own filename and each player a unique `name`.

The goal is to defeat Oliver Collins. The preview shuffles two Awake MJ018 receipts, a Heavy Axe
and a Juggernaut Sledgehammer among two Awake pickups, the first chest and Oliver's boss reward.
Set `extra_pickups: true` to add an Antique Coin to the pool and the check between the lockers.
`partner: none` (the default) sets aside a partner you pick at an Underground Mistle, or bring
back into the Underground after its story ends, with a notice. The partners the Underground's
story sets, Oliver and then Louis, stay, so a first run plays as vanilla. `partner: vanilla`
keeps the game's behaviour everywhere. The mod learns the setting when it connects, so a character
played before connecting keeps its partner.

This package provides seed generation for the Underground preview. In-game delivery and
verification of a generated room are tracked separately.
