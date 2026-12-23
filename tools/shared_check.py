"""Check that the files this repository copies from game-mod-libs are the same as there.

    python -E -s tools/shared_check.py <game-mod-libs folder> [--list FILE] [--root DIR]

The list (default tools/shared.txt) holds one path per line, relative to both repositories; # starts
a comment. Each file must exist in both and be byte for byte the same (line endings included).
Prints one line per problem and exits 1 if there was any.
"""

import argparse
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parent.parent


def listed(text: str) -> list[str]:
    """The paths in a list file: one per line, # comments and blank lines left out."""
    paths = []
    for line in text.splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            paths.append(line)
    return paths


def problems(root: Path, source: Path, paths: list[str]) -> list[str]:
    """What differs between the copies under root and the originals under source."""
    found = []
    for path in paths:
        copy, original = root / path, source / path
        if not original.is_file():
            found.append(f"{path}: not in game-mod-libs ({source})")
        elif not copy.is_file():
            found.append(f"{path}: missing here (copy it from {original})")
        elif copy.read_bytes() != original.read_bytes():
            found.append(f"{path}: differs from game-mod-libs' (copy it from {original})")
    return found


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("source", type=Path, help="game-mod-libs' source, as CMake fetched it")
    parser.add_argument("--list", type=Path, default=ROOT / "tools" / "shared.txt")
    parser.add_argument("--root", type=Path, default=ROOT, help="this repository")
    args = parser.parse_args()
    if not args.source.is_dir():
        sys.exit(f"no game-mod-libs at {args.source}: build a strict preset first")

    found = problems(args.root, args.source, listed(args.list.read_text(encoding="utf-8")))
    for problem in found:
        print(problem)
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
