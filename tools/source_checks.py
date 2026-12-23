"""Checks on the mod's sources that the compiler and clang-tidy can't hold.

- Markers: every NOLINT names its checks and gives a reason (`NOLINT(check) -- reason`), and every
  `std-exception: <page or check> -- <reason>` names a page of docs/standards/ or a check.
- Banned types, which clang-tidy's function list can't match (constructors): std::thread
  (std::jthread instead) everywhere, and file streams outside src/dev/.
- Casts between addresses and pointers only in src/base/ (docs/standards/game-memory.md): a
  NOLINT for clang-tidy's reinterpret-cast or int-to-pointer check anywhere else.

docs/standards/README.md lists these with the other checks.
"""

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCE_SUFFIXES = {".cpp", ".hpp", ".h", ".inc"}

NOLINT = re.compile(r"NOLINT(NEXTLINE|BEGIN|END)?\b(.*)")
NOLINT_OK = re.compile(r"^\([A-Za-z0-9.*,-]+\) -- \S")
STD_EXCEPTION = re.compile(r"std-exception:(.*)")
STD_EXCEPTION_OK = re.compile(r"^ ([A-Za-z0-9.-]+) -- \S")

# (pattern, message, folders where it is allowed)
BANNED = [
    (
        re.compile(r"\bstd::thread\b(?!::)"),
        "std::thread: only std::jthread starts threads (docs/standards/threads.md)",
        (),
    ),
    (
        re.compile(r"\bstd::(w?ofstream|w?fstream|basic_ofstream|basic_fstream)\b"),
        "file stream: only the dev diagnostics write files; log through the host "
        "(docs/standards/errors.md)",
        ("src/dev/",),
    ),
    (
        re.compile(r"NOLINT\w*\([^)]*(pro-type-reinterpret-cast|no-int-to-ptr)"),
        "a cast between an address and a pointer: only in src/base/ "
        "(memory::pointer, memory::address; docs/standards/game-memory.md)",
        ("src/base/",),
    ),
]


def pages(root: Path) -> set[str]:
    return {p.stem for p in (root / "docs" / "standards").glob("*.md") if p.stem != "README"}


def check_text(path: str, text: str, known_pages: set[str]) -> list[str]:
    """The problems in one file's text, as `path:line: message`."""
    problems = []
    for number, line in enumerate(text.splitlines(), start=1):
        where = f"{path}:{number}"
        if match := NOLINT.search(line):
            kind, rest = match.group(1) or "", match.group(2)
            if kind != "END" and not NOLINT_OK.match(rest):
                problems.append(
                    f"{where}: NOLINT{kind} must name its checks and give a reason: "
                    "NOLINT(check) -- reason"
                )
        if match := STD_EXCEPTION.search(line):
            ok = STD_EXCEPTION_OK.match(match.group(1))
            name = ok.group(1) if ok else ""
            if not ok:
                problems.append(f"{where}: write std-exception: <page or check> -- <reason>")
            elif name not in known_pages and "-" not in name:
                problems.append(f"{where}: std-exception names no page or check: {name}")
        for pattern, message, allowed in BANNED:
            if pattern.search(line) and not any(path.startswith(a) for a in allowed):
                problems.append(f"{where}: {message}")
    return problems


def sources(root: Path) -> list[Path]:
    return sorted(
        p for p in (root / "src").rglob("*") if p.is_file() and p.suffix in SOURCE_SUFFIXES
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("root", nargs="?", type=Path, default=ROOT, help="the repository")
    args = parser.parse_args()
    known = pages(args.root)
    problems = []
    for path in sources(args.root):
        relative = path.relative_to(args.root).as_posix()
        problems += check_text(relative, path.read_text(encoding="utf-8"), known)
    for problem in problems:
        print(problem)
    if problems:
        print(f"{len(problems)} problem(s)", file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
