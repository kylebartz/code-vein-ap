# Code Vein Underground preview

Install [Archipelago 0.6.8](https://github.com/ArchipelagoMW/Archipelago/releases/tag/0.6.8) or
[0.6.7](https://github.com/ArchipelagoMW/Archipelago/releases/tag/0.6.7).
Open `codevein.apworld` with the Archipelago Launcher to install it. Put the supplied
`CodeVein.yaml` in the generator's player YAML directory and run Generate. To include multiple
players, give each YAML its own filename and each player a unique `name`.

The goal is to defeat Oliver Collins. The preview shuffles two Awake MJ018 receipts, a Heavy Axe
and a Juggernaut Sledgehammer among two Awake pickups, the first chest and Oliver's boss reward.
Set `extra_pickups: true` to add an Antique Coin to the pool and the check between the lockers.
Set `oliver_seal: true` to require Seal: Oliver Collins for Oliver's fight and his reward check.
The Seal takes one Awake MJ018's place in the pool. It is never an inventory item: the mod
reads it from the items the save has received. The mod keeps Oliver's arena closed until the
Seal arrives, with a notice. In the game, the arena stayed closed on its usual approach until the
Seal arrived. With the Seal it opened, stayed open after a loss, a reload of the save offline and
a reconnect, and the next attempt was won. The setting is off by default while this is a partial
preview: the arena isn't yet proved closed after a reload of the save or a loss while the Seal is
missing, nor on its other ways in.
`partner: none` (the default) sets aside a partner you pick at an Underground Mistle, or bring
back into the Underground after its story ends, with a notice. The partners the Underground's
story sets, Oliver and then Louis, stay, so a first run plays as vanilla. `partner: vanilla`
keeps the game's behaviour everywhere. The mod learns the setting when it connects, so a character
played before connecting keeps its partner.

This package provides seed generation for the Underground preview. In-game delivery and
verification of a generated room are tracked separately.
