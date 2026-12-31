"""Assemble a release's three downloads with their checksums and notes, or check a staged set.

    python -E -s tools/release.py assemble <dist> --version V --commit SHA --mtime SECONDS
    python -E -s tools/release.py check <dist> --version V --commit SHA --mtime SECONDS

`assemble` writes SHA256SUMS, provenance.json and NOTES.md (the release's notes) beside the mod's
ZIP, codevein.apworld and the PopTracker ZIP that `task package` built into <dist>. `check` is the
preflight the Release workflow runs before it uploads anything: it reads only <dist> and this
checkout, never what `assemble` decided, and prints one line per problem and exits 1 if there is
any, so a missing, corrupt or mismatched download stops publication.
"""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import zipfile

import pickup_texture

ROOT = Path(__file__).resolve().parent.parent

DLL = "CodeVein/Binaries/Win64/scripts/code-vein-ap.dll"
# The pickup texture pak the mod requires, and the notices beside the DLL (src/CMakeLists.txt).
PAK = f"CodeVein/Content/Paks/{pickup_texture.PAK}"
NOTICES = f"CodeVein/Binaries/Win64/scripts/{pickup_texture.NOTICES}"
# The libraries code-vein-ap.dll links, each with its license in NOTICES (src/CMakeLists.txt).
LIBRARIES = (
    "game-mod-libs (https://github.com/kylebartz/game-mod-libs)",
    "apclientpp (https://github.com/black-sliver/apclientpp)",
    "JSON for Modern C++ (https://github.com/nlohmann/json)",
    "IXWebSocket (https://github.com/machinezone/IXWebSocket)",
    "Mbed TLS (https://github.com/Mbed-TLS/mbedtls)",
    "zlib (https://github.com/madler/zlib)",
)
# Full UTF-8 notices from the pinned sources, including the extra json.hpp attributions.
# Recheck the texts before updating this digest on dependency changes.
NOTICES_SHA256 = "ef3626e13ba3c00c3ec09627e49cab241f6949eac4637c0b53a05851f1e34c90"
APWORLD = "codevein.apworld"
NOTES = """\
**Preview: nothing is playable yet.** Built from {commit} by the Release workflow; the three
downloads below come from that one commit.

| Download | For | Install |
|---|---|---|
| `{mod}` | players | unzip into the Code Vein folder (`steamapps/common/CODE VEIN`); the mod needs a loader that provides the hot-reload contract, not included yet (README, "Running a development build") |
| `{apworld}` | seed generators | put it in Archipelago's `custom_worlds` folder, or open it with the Archipelago Launcher |
| `{pack}` | tracker users (optional) | put it in PopTracker's `packs` folder without unpacking it, then load **Code Vein - Underground**, **Checks Only** |

Made for: Code Vein on Steam, build 1.53.93354, the only build the mod supports (README,
"Requirements"). The apworld was installed into clean Archipelago 0.6.8 and 0.6.7 and generated
seeds there (apworld/README.md, "Generate with a clean install"). The pack asks for PopTracker
0.36.0 or newer (its manifest's minimum) and was verified in 0.36.0 (research/poptracker.md); it
has no map until the map's redistribution is verified (docs/scope.md, "PopTracker pack").

Check the downloads: README, "Releases" (`sha256sum -c SHA256SUMS`, `gh attestation verify`).
"""


def names(version):
    """The three downloads' file names for a version."""
    return {
        "mod": f"code-vein-ap-{version}.zip",
        "apworld": APWORLD,
        "pack": f"code-vein-poptracker-{version}.zip",
    }


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def read_zip(path):
    """A ZIP's members as {name: bytes} and its entries; raises ValueError if it is damaged."""
    try:
        with zipfile.ZipFile(path) as archive:
            bad = archive.testzip()
            if bad is not None:
                raise ValueError(f"{path.name}: {bad} is damaged")
            return {info.filename: archive.read(info) for info in archive.infolist()}, [
                info for info in archive.infolist()
            ]
    except (OSError, zipfile.BadZipFile) as error:
        raise ValueError(f"{path.name}: not a readable ZIP ({error})") from error


def assemble(dist, version, commit, mtime):
    """Write SHA256SUMS, provenance.json and NOTES.md for the three downloads in dist."""
    files = names(version)
    sums = []
    hashes = {}
    for name in files.values():
        hashes[name] = sha256((dist / name).read_bytes())
        sums.append(f"{hashes[name]}  {name}\n")
    # Each file of the mod's ZIP too, so a rebuild's DLL can be compared (README, "Releases").
    contents, _ = read_zip(dist / files["mod"])
    for member in sorted(contents):
        sums.append(f"{sha256(contents[member])}  {member}\n")
    (dist / "SHA256SUMS").write_text("".join(sums), encoding="utf-8", newline="\n")
    provenance = {"version": version, "commit": commit, "source_date_epoch": mtime, "files": hashes}
    (dist / "provenance.json").write_text(
        json.dumps(provenance, indent=2) + "\n", encoding="utf-8", newline="\n"
    )
    (dist / "NOTES.md").write_text(
        NOTES.format(commit=commit, **files), encoding="utf-8", newline="\n"
    )


def shared_data():
    """The checkout's world.json and tracker.json, generated now by tools/shared_data.py."""
    with tempfile.TemporaryDirectory() as directory:
        subprocess.run(
            [sys.executable, "-E", "-s", str(ROOT / "tools/shared_data.py"), "--output", directory],
            check=True,
            stdout=subprocess.DEVNULL,
        )
        return {
            name: (Path(directory) / name).read_bytes() for name in ("world.json", "tracker.json")
        }


def checkout_files(folder, prefix=""):
    """The files under a checkout folder as {prefix + relative name: bytes}, caches left out."""
    return {
        prefix + path.relative_to(folder).as_posix(): path.read_bytes()
        for path in sorted(folder.rglob("*"))
        if path.is_file() and "__pycache__" not in path.parts and path.suffix != ".pyc"
    }


def check_entries(name, entries, mtime):
    """A ZIP that rebuilds byte for byte: members sorted, each dated the commit's time."""
    found = []
    listed = [info.filename for info in entries]
    if listed != sorted(set(listed)):
        found.append(f"{name}: members duplicated or not in sorted order")
    # A ZIP keeps the time to two seconds, rounded down.
    date = time.gmtime(max(mtime, 315532800) // 2 * 2)[:6]
    dates = {info.date_time for info in entries} - {date}
    if dates:
        found.append(f"{name}: members dated {sorted(dates)[0]}, not the commit's {date}")
    return found


def texture():
    """The checkout's pak and notices, written now by tools/pickup_texture.py from its assets."""
    with tempfile.TemporaryDirectory() as directory:
        output = Path(directory)
        pak = pickup_texture.build_from_assets(ROOT / "assets/archipelago", output)
        return {PAK: pak.read_bytes(), NOTICES: (output / pickup_texture.NOTICES).read_bytes()}


def check_mod(name, contents, version):
    if set(contents) != {DLL, PAK, NOTICES}:
        return [f"{name}: holds {sorted(contents)}, not {sorted([DLL, PAK, NOTICES])}"]
    dll = contents[DLL]
    try:
        expected = texture()
    except (OSError, ValueError) as error:
        return [f"{name}: cannot rebuild pickup texture: {error}"]
    found = [f"{name}: {PAK} isn't the checkout's"] if contents[PAK] != expected[PAK] else []
    # The icon's notice opens NOTICES; the libraries' licenses come from the build's sources.
    notices = contents[NOTICES]
    if sha256(notices) != NOTICES_SHA256:
        found.append(f"{name}: {NOTICES} license texts differ from the reviewed notices")
    if not notices.startswith(expected[NOTICES]):
        found.append(f"{name}: {NOTICES} doesn't open with the checkout's icon notice")
    found += [
        f"{name}: {NOTICES} has no license for {library}"
        for library in LIBRARIES
        if f"\n{library}\n\n".encode() not in notices
    ]
    if f"code-vein-ap {version} loaded".encode() not in dll:
        found.append(f"{name}: the DLL doesn't report version {version}")
    if b"code-vein-ap development commands:" in dll:
        found.append(f"{name}: the DLL holds the development commands")
    return found


def check_apworld(contents, data):
    """The apworld is the checkout's world folder, its world.json and Build APWorlds' manifest."""
    expected = checkout_files(ROOT / "apworld/codevein", "codevein/")
    expected["codevein/world.json"] = data["world.json"]
    manifest = {"compatible_version": 7, "version": 7, "game": "Code Vein"}
    found = []
    if set(contents) != set(expected) | {"codevein/archipelago.json"}:
        found.append(f"{APWORLD}: members differ from the checkout's apworld/codevein")
    found += [
        f"{APWORLD}: {member} differs from the checkout's"
        for member in sorted(expected)
        if member in contents and contents[member] != expected[member]
    ]
    try:
        if json.loads(contents.get("codevein/archipelago.json", b"")) != manifest:
            found.append(f"{APWORLD}: archipelago.json isn't {manifest}")
    except ValueError:
        found.append(f"{APWORLD}: archipelago.json isn't JSON")
    return found


def check_pack(name, contents, version, data):
    """The public pack: Checks Only, the checkout's tracker payload, no art but its own icons."""
    found = []
    try:
        manifest = json.loads(contents.get("manifest.json", b""))
    except ValueError:
        return [f"{name}: manifest.json isn't JSON"]
    variants = sorted(manifest.get("variants", {}))
    if variants != ["checks"]:
        found.append(f"{name}: variants {variants}, not checks alone")
    package_version = manifest.get("package_version")
    if package_version != version:
        found.append(f"{name}: package_version {package_version}, not {version}")
    if contents.get("tracker.json") != data["tracker.json"]:
        found.append(f"{name}: tracker.json isn't the checkout's tracker projection")
    tracker = json.loads(data["tracker.json"])
    try:
        locations = json.loads(contents.get("data/locations.json", b"[]"))
    except ValueError:
        locations = []
    if [row.get("short_name") for row in locations] != [row["key"] for row in tracker["locations"]]:
        found.append(f"{name}: data/locations.json doesn't list the projection's checks")
    own = checkout_files(ROOT / "poptracker/pack")
    own.pop("manifest.json")
    for member in ("route.json", "images/underground.png"):
        own.pop(member)
    for member in sorted(own):
        if contents.get(member) != own[member]:
            found.append(f"{name}: {member} missing or not the checkout's")
    generated = {
        "manifest.json",
        "tracker.json",
        "scripts/catalog.lua",
        "data/items.json",
        "data/locations.json",
        "checks/layout.json",
    }
    extra = set(contents) - set(own) - generated
    if extra:
        found.append(f"{name}: holds files the public pack leaves out: {sorted(extra)}")
    return found


def read_sums(text):
    sums = {}
    for line in text.splitlines():
        digest, _, path = line.partition("  ")
        sums[path] = digest
    return sums


def check(dist, version, commit, mtime):
    """Every problem with the staged set in dist, as lines; none if it may be published."""
    files = names(version)
    expected = {*files.values(), "SHA256SUMS", "provenance.json", "NOTES.md"}
    present = {path.name for path in dist.iterdir()} if dist.is_dir() else set()
    found = [f"missing: {name}" for name in sorted(expected - present)]
    found += [f"unexpected: {name}" for name in sorted(present - expected)]
    if found:
        return found

    data = shared_data()
    hashes, contents = {}, {}
    for key, name in files.items():
        raw = (dist / name).read_bytes()
        hashes[name] = sha256(raw)
        try:
            contents[key], entries = read_zip(dist / name)
        except ValueError as error:
            found.append(str(error))
            continue
        found += check_entries(name, entries, mtime)
    if found:
        return found
    found += check_mod(files["mod"], contents["mod"], version)
    found += check_apworld(contents["apworld"], data)
    found += check_pack(files["pack"], contents["pack"], version, data)

    sums = read_sums((dist / "SHA256SUMS").read_text(encoding="utf-8"))
    listed = dict(hashes) | {name: sha256(raw) for name, raw in contents["mod"].items()}
    if sums != listed:
        found.append("SHA256SUMS doesn't match the downloads and the mod's files")
    try:
        provenance = json.loads((dist / "provenance.json").read_text(encoding="utf-8"))
    except ValueError:
        provenance = {}
    actual = {"version": version, "commit": commit, "source_date_epoch": mtime, "files": hashes}
    for key, value in actual.items():
        if provenance.get(key) != value:
            found.append(f"provenance.json: {key} is {provenance.get(key)!r}, not {value!r}")
    if commit not in (dist / "NOTES.md").read_text(encoding="utf-8"):
        found.append(f"NOTES.md doesn't name commit {commit}")
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("command", choices=["assemble", "check"])
    parser.add_argument("dist", type=Path, help="the folder task package wrote")
    parser.add_argument("--version", required=True)
    parser.add_argument("--commit", required=True, help="the commit the set is built from")
    parser.add_argument("--mtime", type=int, required=True, help="the commit's time (seconds)")
    args = parser.parse_args()
    if args.command == "assemble":
        try:
            assemble(args.dist, args.version, args.commit, args.mtime)
        except (OSError, ValueError) as error:
            sys.exit(f"release.py: {error}")
        return 0
    found = check(args.dist, args.version, args.commit, args.mtime)
    for problem in found:
        print(problem)
    if not found:
        print(f"release.py: {args.dist} holds a complete set for {args.version} ({args.commit})")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
