# Code Vein AP World

The [setup guide](codevein/docs/setup_en.md) explains how to install the archive and generate a
seed with the [sample player YAML](CodeVein.yaml). Build and framework tests use
Archipelago 0.6.7. The resulting archive has been tested with the 0.6.7 and 0.6.8 generators.

## Build and test

Use a dedicated [Archipelago 0.6.7 source checkout](https://github.com/ArchipelagoMW/Archipelago/tree/0.6.7)
outside this repository and follow its [source setup guide](https://github.com/ArchipelagoMW/Archipelago/blob/0.6.7/docs/running%20from%20source.md)
to install dependencies into a virtual environment. Set `AP_SOURCE` to that checkout's absolute
path and `AP_PYTHON` to its virtual environment's absolute Python executable path.

From the Code Vein repository root:

```sh
task -d apworld package
mkdir -p "$AP_SOURCE/custom_worlds"
cp build/apworld/codevein.apworld "$AP_SOURCE/custom_worlds/"
task -d apworld test
```

Build before installing. The package task stages the world in the clean source checkout's
`worlds/codevein`, generates `world.json` from the shared catalog, and invokes Archipelago's
**Build APWorlds** component with `--skip_open_folder`, so it opens no file manager. The task
removes its staging folder on exit. The test task
exercises the installed ZIP through Archipelago's world test framework with both option values.

## Generate with a clean install

Install the ZIP into a fresh Archipelago 0.6.7 or 0.6.8 distribution. Under its writable install
directory, create `solo-players/` and `duo-players/`. Copy the sample YAML into both. Add a second
copy in `duo-players/` with a different file and player name and set `extra_pickups: true` in
that copy. From the install directory on Linux:

```sh
./ArchipelagoGenerate --player_files_path solo-players --outputpath solo-output --seed 77 --spoiler 2
./ArchipelagoGenerate --player_files_path duo-players --outputpath duo-output --seed 77 --spoiler 2
```

The `oliver_seal` option (#120) was built and tested with Archipelago 0.6.8 only
([evidence](../research/shared-data.md#olivers-seal-120)).

The solo output has four randomized checks. The two-player output has nine across both
players. Each player has a local Oliver completion event and slot metadata that follows
the [shared data contract](../data/README.md#preview-slot-data-contract-for-77-and-78).

Both Linux release versions generated seed 77 with the same active check IDs and item totals,
including two Awake receipts per player and the Coin for the slot with extra pickups enabled.
Both two-player rooms had six cross-slot placements and the same slot metadata.
Archipelago 0.6.8 MultiServer also hosted its generated two-player room over loopback. Connecting
to the two slots reported four and five unchecked locations respectively and returned the exact
slot metadata from the generator. This is the version used by the
[fixed #19 test rig](../research/ap-test-rig.md).
