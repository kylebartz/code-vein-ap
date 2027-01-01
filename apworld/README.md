# Code Vein AP World

The [setup guide](codevein/docs/setup_en.md) explains how to install the archive and generate a
seed with the [sample player YAML](CodeVein.yaml). The archive is built without Archipelago and
has been tested with the 0.6.7 and 0.6.8 generators; framework tests use an Archipelago source
checkout.

## Build and test

From the Code Vein repository root, with Python 3.11 or newer:

```sh
task -d apworld package    # build/apworld/codevein.apworld
```

`package.py` writes what Archipelago 0.6.8's **Build APWorlds** component writes for this world:
the files of `codevein/`, the `world.json` generated from the shared catalog and the
`archipelago.json` manifest (`game`, `version` 7, `compatible_version` 7), with the members sorted
and dated `--mtime` (the commit's time in a release), so the same sources give the same bytes. Its
archive held the same members, byte for byte, as Build APWorlds' from the same commit (#80).
A release builds it with the other two downloads (README, "Releases").

The framework tests need a dedicated
[Archipelago source checkout](https://github.com/ArchipelagoMW/Archipelago/tree/0.6.8) outside
this repository, with its dependencies in a virtual environment (its
[source setup guide](https://github.com/ArchipelagoMW/Archipelago/blob/0.6.8/docs/running%20from%20source.md)).
Set `AP_SOURCE` to that checkout's absolute path and `AP_PYTHON` to its virtual environment's
absolute Python executable path, then:

```sh
mkdir -p "$AP_SOURCE/custom_worlds"
cp build/apworld/codevein.apworld "$AP_SOURCE/custom_worlds/"
task -d apworld test
```

The test task exercises the installed ZIP through Archipelago's world test framework with both
option values. The default archive is the 34-check catalog. To test the five-check preview
fixture instead, build it with `python3 -E -s apworld/package.py --preview`, install that archive
alone and set `CODE_VEIN_TEST_PREVIEW=1` ([data/README.md](../data/README.md#five-check-preview-fixture)).
The mod refuses rooms of the preview fixture.

## Generate with a clean install

Install the ZIP into a fresh Archipelago 0.6.7 or 0.6.8 distribution. Under its writable install
directory, create `solo-players/` and `duo-players/`. Copy the sample YAML into both. Add a second
copy in `duo-players/` with a different file and player name and set `extra_pickups: true` in
that copy. From the install directory on Linux:

```sh
./ArchipelagoGenerate --player_files_path solo-players --outputpath solo-output --seed 77 --spoiler 2
./ArchipelagoGenerate --player_files_path duo-players --outputpath duo-output --seed 77 --spoiler 2
```

The `oliver_seal` option (#120) was built and tested with Archipelago 0.6.8
([evidence](../research/shared-data.md#olivers-seal-120)); 0.6.7 has generated with it on (below).

Before #124 the archive was the five-check preview; the results below are from then. A
current archive gives 33 checks per player, 34 with `extra_pickups`
([evidence](../research/shared-data.md#activation-124-wave-38)). The solo output had four
randomized checks. The two-player output had nine across both players. Each player has a local
Oliver completion event and slot metadata that follows the [shared data contract](../data/README.md#preview-slot-data-contract-for-77-and-78).

Both Linux release versions generated seed 77 with the same active check IDs and item totals,
including two Awake receipts per player and the Coin for the slot with extra pickups enabled.
Both two-player rooms had six cross-slot placements and the same slot metadata.
Archipelago 0.6.8 MultiServer also hosted its generated two-player room over loopback. Connecting
to the two slots reported four and five unchecked locations respectively and returned the exact
slot metadata from the generator. This is the version used by the
[fixed #19 test rig](../research/ap-test-rig.md).

For #80 the `codevein.apworld` of a release set (`task package VERSION=0.1.0-preview.1`, commit
`ed297a5`) was installed, from the set alone, into a fresh copy of an Archipelago 0.6.8 source
checkout (commit `54803be`) and of the 0.6.7 Linux distribution, each with its own home folder
and no desktop. 0.6.8's framework tests passed (45). Both generated seed 77 solo, two-player
(the second with `extra_pickups: true`) and solo with `oliver_seal: true`, with the same
placements in each version: four checks, nine, and four with the Seal at UC4, not Oliver's.
