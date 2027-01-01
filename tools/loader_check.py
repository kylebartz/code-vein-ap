"""Check the release candidate's mod ZIP: the winmm.dll layout (#139, research/release-loader.md).

    python -E -s tools/loader_check.py <zip> --version V [--smoke <folder>]

The candidate is built by the *-release-winmm presets and zipped by cmake/package.cmake. This
checks what the ZIP must hold for a drag-and-drop install and nothing else: exactly the files in
LAYOUT, no development install, and a winmm.dll that forwards every export in src/loader/winmm.def
to the system's winmm.dll, exports nothing else but the mod's contract, never imports winmm.dll
itself, reports the version and holds no development command. It reads the PE's tables only;
whether Windows resolves the forwarders is tests/loader/winmm_smoke.cc's to show, on Windows.
With --smoke, it also checks the smoke test's folder (build/<preset>-release-winmm/winmm-smoke)
before the smoke runs: both programs there, no winmm.dll beside the runner, and the case
program's winmm.dll byte for byte the ZIP's.
Prints one line per problem and exits 1 if there is any. tools/release.py stays the default
release's preflight until the candidate is adopted.
"""

import argparse
import hashlib
from pathlib import Path
import re
import struct
import sys
import zipfile

ROOT = Path(__file__).resolve().parent.parent
DEF = ROOT / "src/loader/winmm.def"

LOADER = "CodeVein/Binaries/Win64/winmm.dll"
NOTICES = "CodeVein/Binaries/Win64/code-vein-ap/THIRD-PARTY-NOTICES.txt"
PAK = "CodeVein/Content/Paks/CodeVeinAP-WindowsNoEditor.pak"
# Every member of the candidate's ZIP, and why it is there.
LAYOUT = {
    LOADER: "the loader with the mod, which the game loads as winmm.dll",
    NOTICES: "the licenses of what winmm.dll holds, and the icon's",
    PAK: "the Archipelago icon, which the mod needs to start",
}
# Members that mean a development install: the hot-reload host loads the mod a second time.
DEVELOPMENT = re.compile(r"(^|/)(scripts/|hot-reload-host\.)")
# What winmm.dll exports besides winmm's: the mod's contract (gml/mod_abi.h).
CONTRACT = {"gml_mod_init", "gml_mod_shutdown"}
# Headings the notices must hold, one per library in winmm.dll (src/CMakeLists.txt).
LIBRARIES = (
    "game-mod-libs (https://github.com/kylebartz/game-mod-libs)",
    "apclientpp (https://github.com/black-sliver/apclientpp)",
    "JSON for Modern C++ (https://github.com/nlohmann/json)",
    "IXWebSocket (https://github.com/machinezone/IXWebSocket)",
    "Mbed TLS (https://github.com/Mbed-TLS/mbedtls)",
    "zlib (https://github.com/madler/zlib)",
    "safetyhook (https://github.com/cursey/safetyhook)",
    "Zydis (https://github.com/zyantific/zydis)",
    "Zycore-C (https://github.com/zyantific/zycore-c)",
)

# The two upstream LICENSE files at the revisions pinned in src/CMakeLists.txt.
LICENSE_SHA256 = {
    "Zydis": "e5e99718209e94baaf3e9cbf6f64aa3329c9e73c63b1ab47e10f29d81974e6f3",
    "Zycore-C": "7991ec4481a82c51d196f7440fda34c578aab51f8b9c7023935c6e03b57638bd",
}

# The smoke test's folder, as the candidate build leaves it (src/loader/CMakeLists.txt).
SMOKE = {
    "winmm-smoke.exe": "the runner, which has no winmm.dll beside it",
    "case/winmm-smoke-case.exe": "the case program, which imports the game's winmm functions",
    "case/winmm.dll": "the candidate the cases load",
}


def forwarders(text):
    """winmm.def's exports: {name: forwarder}."""
    found = {}
    for line in text.splitlines():
        match = re.fullmatch(r'\s+(\S+) = "([^"]+)"', line)
        if match:
            found[match[1]] = match[2]
    return found


class PeError(ValueError):
    pass


def read_pe(data):
    """A PE32+ image's exports {name: forwarder or None} and imported DLL names (lower case).

    An export by ordinal alone (a nonzero function table entry no name points at) is listed as
    "ordinal N with no name".
    A name whose ordinal is past the function table, or whose entry is 0, is a PeError.
    """

    def u16(offset):
        return struct.unpack_from("<H", data, offset)[0]

    def u32(offset):
        return struct.unpack_from("<I", data, offset)[0]

    try:
        nt = u32(0x3C)
        if data[nt : nt + 4] != b"PE\0\0":
            raise PeError("no PE signature")
        sections, optional_size = u16(nt + 6), u16(nt + 20)
        optional = nt + 24
        if u16(optional) != 0x20B:
            raise PeError("not PE32+")
        directories = optional + 112
        table = optional + optional_size
        spans = [
            (u32(s + 12), max(u32(s + 8), u32(s + 16)), u32(s + 20))
            for s in range(table, table + 40 * sections, 40)
        ]

        def offset(rva):
            for start, size, raw in spans:
                if start <= rva < start + size:
                    return raw + rva - start
            raise PeError(f"RVA {rva:#x} is in no section")

        def string(rva):
            at = offset(rva)
            return data[at : data.index(b"\0", at)].decode("ascii")

        export_rva, export_size = u32(directories), u32(directories + 4)
        exports = {}
        if export_rva:
            base = offset(export_rva)
            first, slots, count, functions, names, ordinals = (
                u32(base + n) for n in (16, 20, 24, 28, 32, 36)
            )

            def target(slot):
                rva = u32(offset(functions) + 4 * slot)
                return string(rva) if export_rva <= rva < export_rva + export_size else None

            named = set()
            for i in range(count):
                name, slot = string(u32(offset(names) + 4 * i)), u16(offset(ordinals) + 2 * i)
                # Before anything is classified, the contract's exports included.
                if slot >= slots:
                    raise PeError(
                        f"malformed: export {name} names function {slot} of a table of {slots}"
                    )
                if not u32(offset(functions) + 4 * slot):
                    raise PeError(f"malformed: export {name} has no address")
                named.add(slot)
                exports[name] = target(slot)
            for slot in range(slots):
                if slot not in named and u32(offset(functions) + 4 * slot):
                    exports[f"ordinal {first + slot} with no name"] = target(slot)
        imports = []
        import_rva = u32(directories + 8)
        at = offset(import_rva) if import_rva else None
        while at is not None and u32(at + 12):
            imports.append(string(u32(at + 12)).lower())
            at += 20
        return exports, imports
    except (struct.error, IndexError, UnicodeDecodeError) as error:
        raise PeError(f"malformed: {error}") from error


def check_loader(dll, version, expected):
    try:
        exports, imports = read_pe(dll)
    except PeError as error:
        return [f"{LOADER}: {error}"]
    found = [
        f"{LOADER}: {name} isn't forwarded to {target}"
        for name, target in sorted(expected.items())
        if exports.get(name) != target
    ]
    found += [
        f"{LOADER}: exports {name}, which isn't winmm's or the mod's contract"
        for name in sorted(set(exports) - set(expected) - CONTRACT)
    ]
    found += [
        f"{LOADER}: {name} is missing or forwarded"
        for name in sorted(CONTRACT)
        if name not in exports or exports[name] is not None
    ]
    if "winmm.dll" in imports:
        found.append(f"{LOADER}: imports winmm.dll, which would load itself")
    if f"code-vein-ap {version} loaded".encode() not in dll:
        found.append(f"{LOADER}: doesn't report version {version}")
    if b"code-vein-ap development commands:" in dll:
        found.append(f"{LOADER}: holds the development commands")
    return found


def check_smoke(folder, dll):
    """The problems with the smoke folder, whose loader must be `dll`, the ZIP's."""
    found = [
        f"{folder.name}: has no {member} ({why})"
        for member, why in SMOKE.items()
        if not (folder / member).is_file()
    ]
    if folder.is_dir() and any(entry.name.lower() == "winmm.dll" for entry in folder.iterdir()):
        found.append(f"{folder.name}: unexpected winmm.dll beside the runner")
    loader = folder / "case/winmm.dll"
    if loader.is_file() and loader.read_bytes() != dll:
        found.append(
            f"{folder.name}: case/winmm.dll isn't the ZIP's winmm.dll, so it smokes other bytes"
        )
    return found


def check(path, version, expected=None, smoke=None):
    """The problems with the candidate ZIP at `path` and the `smoke` folder if given, one each."""
    expected = forwarders(DEF.read_text(encoding="utf-8")) if expected is None else expected
    try:
        with zipfile.ZipFile(path) as archive:
            if archive.testzip() is not None:
                return [f"{path.name}: a member is damaged"]
            names = archive.namelist()
            contents = {name: archive.read(name) for name in names if not name.endswith("/")}
    except (OSError, zipfile.BadZipFile) as error:
        return [f"{path.name}: {error}"]
    found = [
        f"{path.name}: holds the development install's {n}" for n in names if DEVELOPMENT.search(n)
    ]
    found += [
        f"{path.name}: has no {member} ({why})"
        for member, why in LAYOUT.items()
        if member not in contents
    ]
    found += [
        f"{path.name}: holds {name}, which isn't in the layout"
        for name in sorted(set(contents) - set(LAYOUT))
        if not DEVELOPMENT.search(name)
    ]
    if len(names) != len(set(names)):
        found.append(f"{path.name}: holds a member twice")
    if LOADER in contents:
        found += check_loader(contents[LOADER], version, expected)
    if smoke is not None and LOADER in contents:
        found += check_smoke(smoke, contents[LOADER])
    if NOTICES in contents:
        found += check_notices(contents[NOTICES], path.name)
    return found


def check_notices(data, name):
    found = []
    for library in LIBRARIES:
        _, heading, body = data.partition(f"\n{library}\n\n".encode())
        if not heading:
            found.append(f"{name}: {NOTICES} has no license for {library}")
            continue
        if expected := LICENSE_SHA256.get(library.split()[0]):
            # Both LICENSE files end in two newlines. The next heading adds one.
            section, separator, _ = body.partition(b"\n\n\n")
            if separator:
                section += b"\n\n"
            if hashlib.sha256(section).hexdigest() != expected:
                found.append(f"{name}: {NOTICES} has a changed notice for {library}")
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("zip", type=Path)
    parser.add_argument("--version", required=True)
    parser.add_argument("--smoke", type=Path, help="the smoke test's folder, checked too")
    arguments = parser.parse_args()
    found = check(arguments.zip, arguments.version, smoke=arguments.smoke)
    for line in found:
        print(line)
    if not found:
        print(f"{arguments.zip.name}: the candidate layout is complete")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
