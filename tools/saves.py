r"""Back up, restore and list named sets of Code Vein saves, for testing at known points.

    python -E -s tools/saves.py list
    python -E -s tools/saves.py backup <name> [--note TEXT] [--replace]
    python -E -s tools/saves.py restore <name>

A set is a copy of the whole SaveGames folder (every account's saves, and the mod's
`archipelago` folder beside them) in local/saves/<name>/, with a note. Restoring replaces the
SaveGames folder's contents with the set's, after copying what was there to the set `_previous`,
so the last restore can always be undone (`restore _previous`). Close the game first: it keeps
its save in memory and writes it back.

The SaveGames folder defaults to %LOCALAPPDATA%\CodeVein\Saved\SaveGames on Windows; elsewhere
(the game under Proton or Wine) give it with --saves, e.g. <Steam library>/steamapps/compatdata/
678960/pfx/drive_c/users/steamuser/AppData/Local/CodeVein/Saved/SaveGames. The standard sets the
project relies on are listed in README.md, "Test saves".
"""

import argparse
from datetime import datetime
from datetime import timezone
import json
import os
from pathlib import Path
import re
import shutil
import sys

if sys.version_info < (3, 11):
    sys.exit("needs Python 3.11 or newer")

REPO = Path(__file__).resolve().parent.parent
SETS = REPO / "local/saves"
INFO = "set.json"
FILES = "SaveGames"
PREVIOUS = "_previous"  # what the last restore replaced
NAME = re.compile(r"[A-Za-z0-9][A-Za-z0-9._-]*")


def default_saves() -> Path | None:
    local = os.environ.get("LOCALAPPDATA")
    return Path(local) / "CodeVein/Saved/SaveGames" if sys.platform == "win32" and local else None


def set_name(text: str) -> str:
    if not NAME.fullmatch(text):
        raise argparse.ArgumentTypeError(
            f"a set name is letters, digits, '.', '_' and '-', starting with a letter or digit: "
            f"{text!r}"
        )
    return text


def read_info(path: Path) -> dict:
    try:
        return json.loads((path / INFO).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}


def save_set(saves: Path, dest: Path, note: str) -> None:
    """Copies the SaveGames folder into the set folder `dest`, replacing what was there."""
    tmp = dest.with_name(dest.name + ".partial")
    shutil.rmtree(tmp, ignore_errors=True)
    shutil.copytree(saves, tmp / FILES)
    info = {"note": note, "made": datetime.now(timezone.utc).isoformat(timespec="seconds")}
    (tmp / INFO).write_text(json.dumps(info, indent=2) + "\n", encoding="utf-8")
    shutil.rmtree(dest, ignore_errors=True)
    tmp.rename(dest)


def file_count(path: Path) -> int:
    return sum(1 for p in path.rglob("*") if p.is_file())


def cmd_list(args: argparse.Namespace) -> None:
    sets = sorted(p for p in args.sets.glob("*") if (p / INFO).is_file())
    if not sets:
        print(f"no save sets in {args.sets}")
    for p in sets:
        info = read_info(p)
        made = info.get("made", "?")[:16].replace("T", " ")
        note = info.get("note", "")
        print(f"{p.name:24} {made}  {note}")


def cmd_backup(args: argparse.Namespace) -> None:
    saves = need_saves(args)
    dest = args.sets / args.name
    if dest.exists() and not args.replace:
        note = read_info(dest).get("note", "")
        sys.exit(f"set {args.name} exists (note: {note!r}); --replace")
    save_set(saves, dest, args.note)
    print(f"saved {file_count(dest / FILES)} files from {saves} as {args.name}")


def cmd_restore(args: argparse.Namespace) -> None:
    saves = need_saves(args)
    src = args.sets / args.name / FILES
    if not src.is_dir():
        sys.exit(f"no set {args.name} in {args.sets} (task saves lists them)")
    if args.name != PREVIOUS:
        save_set(saves, args.sets / PREVIOUS, f"before restoring {args.name}")
    for child in saves.iterdir():
        if child.is_dir() and not child.is_symlink():
            shutil.rmtree(child)
        else:
            child.unlink()
    shutil.copytree(src, saves, dirs_exist_ok=True)
    undo = "" if args.name == PREVIOUS else f"; undo with: restore {PREVIOUS}"
    print(f"restored {args.name} ({file_count(src)} files) into {saves}{undo}")


def need_saves(args: argparse.Namespace) -> Path:
    if args.saves is None:
        sys.exit("give the SaveGames folder with --saves (the default is only known on Windows)")
    if not args.saves.is_dir():
        sys.exit(f"not a folder: {args.saves}")
    # restore empties this folder: make sure it is the game's.
    if args.saves.resolve().name != FILES:
        sys.exit(f"not a SaveGames folder: {args.saves}")
    if args.sets.resolve().is_relative_to(args.saves.resolve()):
        sys.exit("the save sets can't live inside the SaveGames folder")
    return args.saves


def main(argv: list[str] | None = None) -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "--saves", type=Path, default=default_saves(),
        help=r"the SaveGames folder; default on Windows: %%LOCALAPPDATA%%\CodeVein\Saved\SaveGames",
    )  # fmt: skip
    parser.add_argument(
        "--sets", type=Path, default=SETS, help="where sets live; default: local/saves/"
    )
    sub = parser.add_subparsers(required=True)

    p = sub.add_parser("list", help="list the save sets with their notes")
    p.set_defaults(run=cmd_list)

    p = sub.add_parser("backup", help="copy the current saves into a named set")
    p.add_argument("name", type=set_name)
    p.add_argument("--note", default="", help="what the set is: the story point, the character")
    p.add_argument("--replace", action="store_true", help="overwrite a set of the same name")
    p.set_defaults(run=cmd_backup)

    p = sub.add_parser("restore", help="replace the current saves with a set (game closed)")
    p.add_argument("name", type=lambda t: t if t == PREVIOUS else set_name(t))
    p.set_defaults(run=cmd_restore)

    args = parser.parse_args(argv)
    args.run(args)


if __name__ == "__main__":
    main()
