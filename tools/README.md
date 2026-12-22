# Tools

Scripts that work on the game's files for research and for the shared tables: identifying a
build, reading paks and assets, extracting names. None of them is part of the mod.

| Tool | Task | Does |
|---|---|---|
| `game_files.py` | `task game-id GAME_DIR=<install>`, `task game-copy GAME_DIR=<install>` | prints the build of an install (from the exe's SHA-256); copies the exe and paks into `local/game/` with a `VERSION` file |
| `host.py` | `task host -- <command> [HOST_PORT=<host>:<port>]` | sends one command to the hot-reload host (`status`, `reload`, `load`, `unload`, `log [lines]`) and prints the reply; exits 1 on an error reply or no connection |
| `saves.py` | `task saves`, `task save-backup SAVE_SET=<name> [NOTE=…]`, `task save-restore SAVE_SET=<name>` (`SAVE_DIR=` off Windows) | lists, makes and restores named copies of the `SaveGames` folder in `local/saves/`; a restore keeps what it replaced as `_previous` ([docs/dev-setup.md](../docs/dev-setup.md)) |
| `sigscan.py` | `task sigscan [GAME_DIR=<folder or exe>]` | checks every signature in `src/build/signatures.inc` against an exe (default `local/game/`): one match, the section, and the RVA it resolves to, against the one recorded for the build. Exits 1 if any fails |

Run a tool through its task, or directly with `python -I tools/<tool>.py --help` (`python3` on
Linux and macOS).

## Requirements

Python 3.11 or newer, nothing else. The Nix dev shell has it; on Windows, the
[python.org](https://www.python.org/downloads/windows/) installer or
`winget install Python.Python.3.13`.

## Rules for a tool

- **Paths are arguments.** Nothing about one machine: no install folders, user names or drive
  letters in the code. A default may point inside this repository (`local/`), found from the
  script's own location.
- **Game files are only read.** Open them read-only, never write next to them. Output goes under
  `local/` (gitignored), or to stdout; never commit what a tool extracts from the game
  (README, "Repository rules"). The one tool that writes outside `local/` is `saves.py`'s
  restore, into the save folder it is given, after keeping a copy of what it replaces.
- **Plain Python on every platform.** The standard library only, unless a dependency is truly
  needed (then say so here and in the tool's help). Use `pathlib`, open text with an explicit
  `encoding`, and don't shell out to Unix tools: it must run on Windows without Nix.
- **Run isolated** (`python -I`): no user site-packages, no `PYTHON*` variables, and the script's
  folder is not on the import path. A tool that uses another one's code puts its own folder
  on the path first (`sys.path.insert(0, <this file's folder>)`) and imports it by name, as
  `sigscan.py` does with `game_files.py`; never the current folder.
- **A task for each tool** in `Taskfile.yaml` (run from the caller's folder, so relative paths
  work), listed in the table above.
- **Help and errors.** `argparse` with a one-line description; exit with a message, not a
  traceback, for a wrong path or input. Tools that read files the game's build
  determines say which build they were checked on (`research/README.md`).
- **Tested** where it can be without the game: a `test_<tool>.py` beside it (`unittest`, on
  made-up files), run by `task test` and CI on Linux and Windows.
- **Formatted** with `task fmt` (ruff, `ruff.toml`).
