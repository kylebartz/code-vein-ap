"""Check the mod's byte signatures against a game exe, without the game running.

    python -E -s tools/sigscan.py [<game folder or exe>] [--signatures <file>]

Reads the signatures from src/build/internal/build/signatures.inc (the file the mod's scanner
includes) and looks for each one in the exe's executable sections. A signature passes when it
matches exactly once and, if the file records where it resolved on this exe's build (CVAP_EXPECT),
it resolves there. An implementation's pattern is searched as the mod searches it, in the first
`within` bytes of its thunk, at the thunk's RVA recorded for this build (CVAP_THUNK); without one
it is skipped. A member function's (resolve `kVtable`) is read from its class's vtable at the
virtual call's displacement, as the mod reads the default object's: the vtable's RVA on this build
is recorded too (CVAP_VTABLE); without one only the slot is shown. The game folder defaults to
local/game/ (`task game-copy`). Exits 1 if any fails.

The file's format (one macro call per line; the file's own comment has the details):

    CVAP_SIGNATURE(name, "description", "48 8B 05 ?? ?? ?? ??", offset, resolve)
    CVAP_IMPLEMENTATION(name, "Class:Function", "E8 ?? ?? ?? ??", offset, resolve, within)
    CVAP_EXPECT(name, "Steam 1.53.93354", 0x1234567)
    CVAP_THUNK(name, "Steam 1.53.93354", 0x1234567)
    CVAP_VTABLE(name, "Steam 1.53.93354", 0x1234567)

The result is match + offset (resolve `kNone`), or the target of the rel32 at match + offset,
taken as the last field of its instruction (resolve `kRip32`), or for an implementation the vtable
entry at the displacement of the `call` or `jmp qword ptr [reg+disp]` at match + offset (resolve
`kVtable`); an implementation's then has the jmp stubs it leads to followed, at most three. RVAs
are relative to the image base, as in the research notes.
"""

import argparse
from dataclasses import dataclass
from dataclasses import field
import mmap
from pathlib import Path
import re
import struct
import sys

if sys.version_info < (3, 11):
    sys.exit("needs Python 3.11 or newer")

import game_files

REPO = Path(__file__).resolve().parent.parent
SIGNATURES = REPO / "src/build/internal/build/signatures.inc"

SIGNATURE_RE = re.compile(
    r'^\s*CVAP_SIGNATURE\(\s*(\w+)\s*,\s*"([^"]*)"\s*,\s*"([^"]*)"\s*,\s*(\w+)\s*,\s*(\w+)\s*\)',
    re.M,
)
IMPLEMENTATION_RE = re.compile(
    r'^\s*CVAP_IMPLEMENTATION\(\s*(\w+)\s*,\s*"([^"]*)"\s*,\s*"([^"]*)"\s*,\s*(\w+)\s*,\s*(\w+)\s*,'
    r"\s*(\w+)\s*\)",
    re.M,
)
EXPECT_RE = re.compile(r'^\s*CVAP_EXPECT\(\s*(\w+)\s*,\s*"([^"]*)"\s*,\s*(\w+)\s*\)', re.M)
THUNK_RE = re.compile(r'^\s*CVAP_THUNK\(\s*(\w+)\s*,\s*"([^"]*)"\s*,\s*(\w+)\s*\)', re.M)
VTABLE_RE = re.compile(r'^\s*CVAP_VTABLE\(\s*(\w+)\s*,\s*"([^"]*)"\s*,\s*(\w+)\s*\)', re.M)
MAX_JMPS = 3  # the stubs an implementation's call leads through (build/scan.cc's FindInThunk)
RESOLVES = ("kNone", "kRip32", "kVtable")

IMAGE_SCN_CNT_CODE = 0x20
IMAGE_SCN_MEM_EXECUTE = 0x20000000


@dataclass
class Signature:
    """A CVAP_SIGNATURE or CVAP_IMPLEMENTATION line, with the RVAs its other lines give.

    An implementation has `within` (the thunk bytes searched) and, by build, its thunks and, for
    a member function (kVtable), its class's vtables.
    """

    name: str
    description: str
    pattern: str
    offset: int
    resolve: str
    line: int
    expect: dict[str, int] = field(default_factory=dict)
    within: int = 0
    thunks: dict[str, int] = field(default_factory=dict)
    vtables: dict[str, int] = field(default_factory=dict)

    @property
    def is_implementation(self) -> bool:
        return self.within > 0

    def regex(self) -> re.Pattern[bytes]:
        parts = []
        for byte in self.pattern.split():
            if byte in ("?", "??"):
                parts.append(b".")
            elif re.fullmatch(r"[0-9A-Fa-f]{2}", byte):
                parts.append(re.escape(bytes([int(byte, 16)])))
            else:
                raise ValueError(f"line {self.line}: {self.name}: not a byte: {byte!r}")
        if not parts:
            raise ValueError(f"line {self.line}: {self.name}: empty pattern")
        # Lookahead, so overlapping matches are counted too.
        return re.compile(b"(?=" + b"".join(parts) + b")", re.S)


def parse(text: str) -> list[Signature]:
    def line(m: re.Match[str]) -> int:
        return text.count("\n", 0, m.start()) + 1

    sigs: dict[str, Signature] = {}
    found = [(m, m.groups() + ("0",)) for m in SIGNATURE_RE.finditer(text)]
    found += [(m, m.groups()) for m in IMPLEMENTATION_RE.finditer(text)]
    for m, (name, description, pattern, offset, resolve, within) in sorted(
        found, key=lambda f: f[0].start()
    ):
        if name in sigs:
            raise ValueError(f"line {line(m)}: {name} is defined twice")
        if resolve not in RESOLVES:
            known = ", ".join(RESOLVES)
            raise ValueError(f"line {line(m)}: {name}: resolve is one of {known}")
        sig = Signature(name, description, pattern, int(offset, 0), resolve, line(m))
        sig.within = int(within, 0)
        if m.re is IMPLEMENTATION_RE and sig.within <= 0:
            raise ValueError(f"line {line(m)}: {name}: within must be positive")
        if m.re is SIGNATURE_RE and resolve == "kVtable":
            raise ValueError(f"line {line(m)}: {name}: kVtable is for an implementation only")
        sig.regex()  # reject a bad pattern now
        sigs[name] = sig
    tables = (
        (EXPECT_RE, "CVAP_EXPECT", lambda s: s.expect, lambda s: True),
        (THUNK_RE, "CVAP_THUNK", lambda s: s.thunks, lambda s: s.is_implementation),
        (VTABLE_RE, "CVAP_VTABLE", lambda s: s.vtables, lambda s: s.resolve == "kVtable"),
    )
    for regex, what, table, applies in tables:
        for m in regex.finditer(text):
            name, build, rva = m.groups()
            if name not in sigs or not applies(sigs[name]):
                raise ValueError(f"line {line(m)}: {what} for unknown {name}")
            table(sigs[name])[build] = int(rva, 0)
    return list(sigs.values())


@dataclass
class Section:
    name: str
    rva: int
    size: int
    raw: int
    raw_size: int
    executable: bool


def sections(image: bytes | mmap.mmap) -> list[Section]:
    if image[:2] != b"MZ":
        raise ValueError("not a PE file (no MZ header)")
    (pe,) = struct.unpack_from("<I", image, 0x3C)
    if image[pe : pe + 4] != b"PE\0\0":
        raise ValueError("not a PE file (no PE signature)")
    count, opt_size = struct.unpack_from("<2xH12xH", image, pe + 4)
    table = pe + 24 + opt_size
    result = []
    for i in range(count):
        name, vsize, rva, raw_size, raw, flags = struct.unpack_from(
            "<8sIIII12xI", image, table + 40 * i
        )
        executable = bool(flags & (IMAGE_SCN_CNT_CODE | IMAGE_SCN_MEM_EXECUTE))
        name = name.rstrip(b"\0").decode("ascii", "replace")
        result.append(Section(name, rva, vsize, raw, raw_size, executable))
    return result


def image_base(image: bytes | mmap.mmap) -> int:
    """The PE32+ optional header's ImageBase, which a vtable's entries are relative to."""
    (pe,) = struct.unpack_from("<I", image, 0x3C)
    (base,) = struct.unpack_from("<Q", image, pe + 24 + 24)
    return base


def virtual_call_offset(code: bytes) -> int | None:
    """The displacement of `call`/`jmp qword ptr [reg+disp]` at the start of `code`, or None.

    As build/scan.cc's VirtualCallOffset: FF /2 or FF /4, after a REX prefix or none, ModRM mod 01
    (disp8) or 10 (disp32), no SIB byte.
    """
    at = 1 if code[0] & 0xF0 == 0x40 else 0
    if len(code) < at + 3 or code[at] != 0xFF:
        return None
    modrm = code[at + 1]
    mod, operation, base = modrm >> 6, (modrm >> 3) & 7, modrm & 7
    if operation not in (2, 4) or base == 4:
        return None
    if mod == 1:
        return struct.unpack_from("<b", code, at + 2)[0]
    if mod == 2 and len(code) >= at + 6:
        return struct.unpack_from("<i", code, at + 2)[0]
    return None


def section_of(secs: list[Section], rva: int) -> Section:
    for s in secs:
        if s.rva <= rva < s.rva + min(s.size or s.raw_size, s.raw_size):
            return s
    raise ValueError(f"RVA {rva:#x} is not in the file")


def rva_to_file(secs: list[Section], rva: int) -> int:
    s = section_of(secs, rva)
    return s.raw + rva - s.rva


@dataclass
class Result:
    sig: Signature
    matches: list[tuple[Section, int]]  # section, RVA of the match
    resolved: int | None = None
    error: str = ""
    skipped: str = ""
    slot: int | None = None  # kVtable: the virtual call's displacement


def matches_in(
    image: bytes | mmap.mmap, secs: list[Section], sig: Signature, build: str
) -> list[tuple[Section, int]]:
    """Every match where the mod looks: the executable sections, or the thunk's first bytes."""
    rx = sig.regex()
    if not sig.is_implementation:
        found = []
        for s in secs:
            if not s.executable:
                continue
            end = s.raw + min(s.size or s.raw_size, s.raw_size)
            found += [(s, s.rva + m.start() - s.raw) for m in rx.finditer(image, s.raw, end)]
        return found
    thunk = sig.thunks[build]
    s = section_of(secs, thunk)
    start = rva_to_file(secs, thunk)
    end = min(start + sig.within, s.raw + min(s.size or s.raw_size, s.raw_size))
    return [(s, thunk + m.start() - start) for m in rx.finditer(image, start, end)]


def virtual_call_at(image: bytes | mmap.mmap, secs: list[Section], rva: int) -> int:
    file_at = rva_to_file(secs, rva)
    disp = virtual_call_offset(bytes(image[file_at : file_at + 8]))
    if disp is None:
        raise ValueError(f"no virtual call at {rva:#x}")
    return disp


def target_of(
    image: bytes | mmap.mmap, secs: list[Section], sig: Signature, match: int, build: str
) -> int | None:
    """Where the match leads, or None for a kVtable line without a vtable for this build."""
    at = match + sig.offset
    if sig.resolve == "kRip32":
        (rel,) = struct.unpack_from("<i", image, rva_to_file(secs, at))
        at += 4 + rel
    if sig.resolve == "kVtable":
        if build not in sig.vtables:
            return None
        slot = sig.vtables[build] + virtual_call_at(image, secs, at)
        (entry,) = struct.unpack_from("<Q", image, rva_to_file(secs, slot))
        at = entry - image_base(image)
    for _ in range(MAX_JMPS if sig.is_implementation else 0):
        file_at = rva_to_file(secs, at)
        if image[file_at] != 0xE9:
            break
        (rel,) = struct.unpack_from("<i", image, file_at + 1)
        at += 5 + rel
    return at


def scan(image: bytes | mmap.mmap, sigs: list[Signature], build: str = "") -> list[Result]:
    secs = sections(image)
    results = []
    for sig in sigs:
        if sig.is_implementation and build not in sig.thunks:
            where = build or "this build"
            results.append(Result(sig, [], skipped=f"no thunk recorded for {where}"))
            continue
        try:
            result = Result(sig, matches_in(image, secs, sig, build))
            if len(result.matches) == 1:
                match = result.matches[0][1]
                if sig.resolve == "kVtable":
                    result.slot = virtual_call_at(image, secs, match + sig.offset)
                result.resolved = target_of(image, secs, sig, match, build)
        except (ValueError, struct.error, IndexError) as e:
            result.error = str(e)
        results.append(result)
    return results


def report(results: list[Result], build: str) -> bool:
    ok = True
    for r in results:
        if r.skipped:
            print(f"{r.sig.name}: skipped ({r.skipped})")
            continue
        problems = []
        if len(r.matches) != 1:
            problems.append(f"{len(r.matches)} matches")
        if r.error:
            problems.append(r.error)
        expected = r.sig.expect.get(build)
        if expected is not None and r.resolved is not None and r.resolved != expected:
            problems.append(f"expected {expected:#x}")
        ok = ok and not problems

        where = ", ".join(f"{s.name}:{rva:#x}" for s, rva in r.matches[:4])
        if len(r.matches) > 4:
            where += ", ..."
        resolved = f"{r.resolved:#x}" if r.resolved is not None else "-"
        check = "" if expected is None else (" (as expected)" if not problems else "")
        status = "FAIL " + "; ".join(problems) if problems else "ok"
        noun = "match" if len(r.matches) == 1 else "matches"
        if r.sig.is_implementation:
            noun += f" in the thunk's first {r.sig.within:#x} bytes"
        if r.slot is not None:
            vtable = "" if build in r.sig.vtables else ", no vtable recorded for this build"
            noun += f", vtable slot {r.slot:#x}{vtable}"
        listed = where or "-"
        print(f"{r.sig.name}: {len(r.matches)} {noun} [{listed}] -> {resolved}{check}: {status}")
    return ok


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "game", type=Path, nargs="?", default=REPO / "local/game",
        help="a game folder (an install or local/game/) or the exe; default: local/game/",
    )  # fmt: skip
    parser.add_argument(
        "--signatures",
        type=Path,
        default=SIGNATURES,
        help="default: src/build/internal/build/signatures.inc",
    )
    args = parser.parse_args(argv)

    if args.game == REPO / "local/game" and not args.game.exists():
        sys.exit("no local/game/: copy the game files there first (task game-copy GAME_DIR=...)")
    exe = game_files.find_exe(args.game)
    try:
        sigs = parse(args.signatures.read_text(encoding="utf-8"))
    except (OSError, ValueError) as e:
        sys.exit(f"{args.signatures}: {e}")
    build = game_files.describe(game_files.sha256(exe))
    print(f"{exe}: {build}, {len(sigs)} signatures")
    if not sigs:
        return 0
    with exe.open("rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as image:
        try:
            results = scan(image, sigs, build)
        except ValueError as e:
            sys.exit(f"{exe}: {e}")
        return 0 if report(results, build) else 1


if __name__ == "__main__":
    sys.exit(main())
