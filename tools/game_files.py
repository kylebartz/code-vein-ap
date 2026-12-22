"""Identify a Code Vein build, and copy the files for static work into local/game/.

    python -I tools/game_files.py identify <install folder or exe>
    python -I tools/game_files.py copy <install folder> [<destination>]

`identify` prints the exe's SHA-256 and the build it belongs to, if known. `copy` copies the exe
and the paks into <destination> (default: local/game/ in this repository), keeping the install's
layout, and writes <destination>/VERSION (research/README.md, "Studying the game"). Files already
copied (same size and modification time) are skipped. The game install is only read.
"""

import argparse
import hashlib
import shutil
import sys
from pathlib import Path

if sys.version_info < (3, 11):
    sys.exit("needs Python 3.11 or newer")

EXE = Path("CodeVein/Binaries/Win64/CodeVein-Win64-Shipping.exe")
PAKS = Path("CodeVein/Content/Paks")

# SHA-256 of the exe -> build. Only the Steam build is targeted so far (AGENTS.md, "Decisions").
KNOWN_BUILDS = {
    # From the co-op mod's write-up (research/prior-art.md); not yet checked by us.
    "8fa550fe00a8c28c8947a9511128c21924860be0bb4ebf5a09b8a6cf50e0e172": "Steam 1.53.93354",
}

REPO = Path(__file__).resolve().parent.parent


def find_exe(path: Path) -> Path:
    if path.is_file():
        return path
    exe = path / EXE
    if not exe.is_file():
        sys.exit(f"not a Code Vein install (no {EXE.as_posix()}): {path}")
    return exe


def sha256(path: Path) -> str:
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def describe(digest: str) -> str:
    return KNOWN_BUILDS.get(digest, "unknown build")


def identify(args: argparse.Namespace) -> None:
    digest = sha256(find_exe(args.game))
    print(f"{describe(digest)}\nsha256 {digest}")


def copy_if_changed(src: Path, dst: Path) -> None:
    s = src.stat()
    if dst.is_file():
        d = dst.stat()
        if d.st_size == s.st_size and int(d.st_mtime) == int(s.st_mtime):
            print(f"unchanged {dst}")
            return
    dst.parent.mkdir(parents=True, exist_ok=True)
    print(f"copying   {dst}")
    shutil.copy2(src, dst)


def copy(args: argparse.Namespace) -> None:
    game = args.game.resolve()
    dest = args.dest.resolve()
    exe = find_exe(game)
    if exe == game:
        sys.exit("copy takes the install folder, not the exe")
    if dest == game or game in dest.parents:
        sys.exit(f"the destination is inside the game install: {dest}")

    files = [EXE] + sorted(p.relative_to(game) for p in (game / PAKS).glob("*.pak"))
    for rel in files:
        copy_if_changed(game / rel, dest / rel)

    digest = sha256(dest / EXE)
    (dest / "VERSION").write_text(f"{describe(digest)}\nsha256 {digest}\n", encoding="utf-8")
    print(f"{describe(digest)}, {len(files) - 1} paks, in {dest}")


def main(argv: list[str] | None = None) -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(required=True)

    p = sub.add_parser("identify", help="print the build of an install or exe")
    p.add_argument(
        "game", type=Path, help="the install folder (steamapps/common/CODE VEIN) or the exe"
    )
    p.set_defaults(run=identify)

    p = sub.add_parser("copy", help="copy the exe and paks for static work")
    p.add_argument("game", type=Path, help="the install folder (steamapps/common/CODE VEIN)")
    p.add_argument(
        "dest", type=Path, nargs="?", default=REPO / "local/game", help="default: local/game/"
    )
    p.set_defaults(run=copy)

    args = parser.parse_args(argv)
    args.run(args)


if __name__ == "__main__":
    main()
