# Code Vein AP World

The [setup guide](codevein/docs/setup_en.md) explains how to install the archive and generate a
seed with the [sample player YAML](CodeVein.yaml). The package targets Archipelago 0.6.7.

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
**Build APWorlds** component. The task removes its staging folder on exit. The test task
exercises the installed ZIP through Archipelago's world test framework with both option values.

## Generate with a clean install

Install the ZIP into a fresh Archipelago 0.6.7 distribution. Under its writable install
directory, create `solo-players/` and `duo-players/`. Copy the sample YAML into both. Add a second
copy in `duo-players/` with a different file and player name and set `extra_pickups: true` in
that copy. From the install directory on Linux:

```sh
./ArchipelagoGenerate --player_files_path solo-players --outputpath solo-output --seed 77 --spoiler 2
./ArchipelagoGenerate --player_files_path duo-players --outputpath duo-output --seed 77 --spoiler 2
```

The solo output has four randomized checks. The two-player output has nine across both
players. Each player has a local Oliver completion event and slot metadata that follows
the [shared data contract](../data/README.md#preview-slot-data-contract-for-77-and-78).
