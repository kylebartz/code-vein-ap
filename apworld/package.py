"""Build codevein.apworld from the world's sources and the shared catalog.

The archive is what Archipelago 0.6.8's Build APWorlds component writes for this world: the
world folder's files under codevein/, the generated world.json and an archipelago.json manifest.
Its members are sorted and dated MTIME, so the same sources give the same bytes.
"""

import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import zipfile

APWORLD = Path(__file__).resolve().parent
ROOT = APWORLD.parent
WORLD = APWORLD / "codevein"

# Build APWorlds' manifest for this world, as Archipelago 0.6.8 writes it (worlds/Files.py,
# APWorldContainer.get_manifest): the container's version 7 and its compatible_version 7, in
# that key order, then the game.
MANIFEST = {"compatible_version": 7, "version": 7, "game": "Code Vein"}
# What Build APWorlds leaves out of every world (Archipelago's data/GLOBAL.apignore), as far as
# a world folder of Python and Markdown can hold it.
IGNORED = {"__pycache__", ".DS_Store", "archipelago.json", ".apignore", ".gitignore"}


def sources():
    """The world folder's files as (member name, path), sorted by name."""
    files = [
        path
        for path in WORLD.rglob("*")
        if path.is_file()
        and not IGNORED & set(path.relative_to(WORLD).parts)
        and path.suffix != ".pyc"
    ]
    return sorted((f"codevein/{path.relative_to(WORLD).as_posix()}", path) for path in files)


def world_json(underground=False):
    """The shared catalog's world table (tools/shared_data.py), as bytes."""
    with tempfile.TemporaryDirectory() as directory:
        command = [sys.executable, str(ROOT / "tools/shared_data.py"), "--output", directory]
        if underground:
            command.append("--underground")
        subprocess.run(command, check=True)
        return (Path(directory) / "world.json").read_bytes()


def members(underground=False):
    """Every member of the archive as {name: bytes}, sorted by name."""
    contents = {name: path.read_bytes() for name, path in sources()}
    contents["codevein/world.json"] = world_json(underground)
    contents["codevein/archipelago.json"] = json.dumps(MANIFEST).encode()
    return dict(sorted(contents.items()))


def write_zip(output, contents, mtime):
    """Write {name: bytes} to a ZIP in that order, each member dated mtime (seconds, UTC)."""
    date = time.gmtime(max(mtime, 315532800))[:6]  # ZIP dates start in 1980
    output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(output, "w") as archive:
        for name, data in contents.items():
            info = zipfile.ZipInfo(name, date)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            archive.writestr(info, data, compresslevel=9)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path)
    parser.add_argument(
        "--underground",
        action="store_true",
        help="private #124 generation tests only, incompatible with the current mod",
    )
    parser.add_argument(
        "--mtime",
        type=int,
        default=315532800,
        help="the members' date in seconds since 1970 (the commit's time for a release)",
    )
    args = parser.parse_args()
    folder = "underground" if args.underground else "apworld"
    output = args.output or ROOT / "build" / folder / "codevein.apworld"
    if args.underground:
        print(
            "Offline generation test only. The current mod cannot use this world.", file=sys.stderr
        )
    write_zip(output, members(args.underground), args.mtime)
    print(output)


if __name__ == "__main__":
    main()
