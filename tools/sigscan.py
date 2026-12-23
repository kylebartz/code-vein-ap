"""Check the mod's byte signatures against a game exe, without the game running.

    python -I tools/sigscan.py [<game folder or exe>] [--signatures <file>]

Reads the signatures from src/build/signatures.inc (the file the mod's scanner includes) and
looks for each one in the exe's executable sections. A signature passes when it matches exactly
once and, if the file records where it resolved on this exe's build (CVAP_EXPECT), it resolves
there. The game folder defaults to local/game/ (`task game-copy`). Exits 1 if any fails.

The file's format (one macro call per line; the file's own comment has the details):

    CVAP_SIGNATURE(name, "description", "48 8B 05 ?? ?? ?? ??", offset, resolve)
    CVAP_EXPECT(name, "Steam 1.53.93354", 0x1234567)

The result is match + offset (resolve `none`), or the target of the rel32 at match + offset,
taken as the last field of its instruction (resolve `rip32`). RVAs are relative to the image
base, as in the research notes.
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

# Tools share code by importing each other from this folder (never from the current one).
sys.path.insert(0, str(Path(__file__).resolve().parent))
import game_files  # pylint: disable=wrong-import-position

REPO = Path(__file__).resolve().parent.parent
SIGNATURES = REPO / "src/build/signatures.inc"

SIGNATURE_RE = re.compile(
    r'^\s*CVAP_SIGNATURE\(\s*(\w+)\s*,\s*"([^"]*)"\s*,\s*"([^"]*)"\s*,\s*(\w+)\s*,\s*(\w+)\s*\)',
    re.M,
)
EXPECT_RE = re.compile(r'^\s*CVAP_EXPECT\(\s*(\w+)\s*,\s*"([^"]*)"\s*,\s*(\w+)\s*\)', re.M)
RESOLVES = ("none", "rip32")

IMAGE_SCN_CNT_CODE = 0x20
IMAGE_SCN_MEM_EXECUTE = 0x20000000


@dataclass
class Signature:
    """A CVAP_SIGNATURE line of signatures.inc, with the RVAs its CVAP_EXPECT lines give."""

    name: str
    description: str
    pattern: str
    offset: int
    resolve: str
    line: int
    expect: dict[str, int] = field(default_factory=dict)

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
    for m in SIGNATURE_RE.finditer(text):
        name, description, pattern, offset, resolve = m.groups()
        if name in sigs:
            raise ValueError(f"line {line(m)}: {name} is defined twice")
        if resolve not in RESOLVES:
            known = ", ".join(RESOLVES)
            raise ValueError(f"line {line(m)}: {name}: resolve is one of {known}")
        sigs[name] = Signature(name, description, pattern, int(offset, 0), resolve, line(m))
        sigs[name].regex()  # reject a bad pattern now
    for m in EXPECT_RE.finditer(text):
        name, build, rva = m.groups()
        if name not in sigs:
            raise ValueError(f"line {line(m)}: CVAP_EXPECT for unknown signature {name}")
        sigs[name].expect[build] = int(rva, 0)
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


def rva_to_file(secs: list[Section], rva: int) -> int:
    for s in secs:
        if s.rva <= rva < s.rva + min(s.size or s.raw_size, s.raw_size):
            return s.raw + rva - s.rva
    raise ValueError(f"RVA {rva:#x} is not in the file")


@dataclass
class Result:
    sig: Signature
    matches: list[tuple[Section, int]]  # section, RVA of the match
    resolved: int | None = None
    error: str = ""


def scan(image: bytes | mmap.mmap, sigs: list[Signature]) -> list[Result]:
    secs = sections(image)
    results = []
    for sig in sigs:
        rx = sig.regex()
        matches = []
        for s in secs:
            if not s.executable:
                continue
            end = s.raw + min(s.size or s.raw_size, s.raw_size)
            for m in rx.finditer(image, s.raw, end):
                matches.append((s, s.rva + m.start() - s.raw))
        result = Result(sig, matches)
        if len(matches) == 1:
            at = matches[0][1] + sig.offset
            try:
                if sig.resolve == "rip32":
                    (rel,) = struct.unpack_from("<i", image, rva_to_file(secs, at))
                    at += 4 + rel
                result.resolved = at
            except (ValueError, struct.error) as e:
                result.error = str(e)
        results.append(result)
    return results


def report(results: list[Result], build: str) -> bool:
    ok = True
    for r in results:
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
        "--signatures", type=Path, default=SIGNATURES, help="default: src/build/signatures.inc"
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
            results = scan(image, sigs)
        except ValueError as e:
            sys.exit(f"{exe}: {e}")
        return 0 if report(results, build) else 1


if __name__ == "__main__":
    sys.exit(main())
