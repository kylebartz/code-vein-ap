"""Bans in the mod's sources that clang-tidy's function list can't match (constructors).

- std::thread everywhere (std::jthread instead: docs/standards/threads.md);
- file streams outside src/dev/ (the mod logs through the host: docs/standards/errors.md).

The markers (NOLINT, std-exception) are checked by game-mod-libs' shared marker check with
tools/markers.toml. docs/standards/README.md lists these with the other checks.
"""

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCE_SUFFIXES = {".cpp", ".hpp", ".h", ".inc"}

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
]


def check_text(path: str, text: str) -> list[str]:
    """The problems in one file's text, as `path:line: message`."""
    problems = []
    for number, line in enumerate(text.splitlines(), start=1):
        where = f"{path}:{number}"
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
    problems = []
    for path in sources(args.root):
        relative = path.relative_to(args.root).as_posix()
        problems += check_text(relative, path.read_text(encoding="utf-8"))
    for problem in problems:
        print(problem)
    if problems:
        print(f"{len(problems)} problem(s)", file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
